// Loads the finished Loudnalyzer.dll the way a DAW does: the tests link the code, this checks the file people get.
// It shares its header with the plugin, so it cannot prove that the header is right. Only a real DAW can. Where that header was
// wrong before, plain numbers stand here.
#include "pluginterfaces/vst2.x/aeffectx.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace
{
    constexpr int block = 512;
    constexpr double rate = 44100.0;
    int failures = 0;
    bool toldLatency = false;
    VstTimeInfo now {};

    void check(bool ok, const char* what)
    {
        std::printf("  %s  %s\n", ok ? "PASS" : "FAIL", what);
        std::fflush(stdout);
        failures += ok ? 0 : 1;
    }

    VstIntPtr VSTCALLBACK host(AEffect*, int opcode, int, VstIntPtr, void* const, float)
    {
        switch (opcode)
        {
            case audioMasterVersion:        return kVstVersion;
            case audioMasterGetTime:        return (VstIntPtr) &now;
            case audioMasterGetSampleRate:  return (VstIntPtr) rate;
            case audioMasterGetBlockSize:   return block;
            case 13:                        toldLatency = true; return 1;
            default:                        return 0;
        }
    }

    void messages(int ms)
    {
        for (const DWORD end = GetTickCount() + (DWORD) ms; GetTickCount() < end; Sleep(5))
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);)
            {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
    }
}

int main(int argc, char* argv[])
{
    if (argc < 2)
        return std::printf("Vst2Load <Loudnalyzer.dll>\n"), 2;
    const HMODULE lib = LoadLibraryA(argv[1]);
    if (lib == nullptr)
        return std::printf("Not loaded, error %lu\n", GetLastError()), 1;

    using Entry = AEffect* (VSTCALLBACK*) (audioMasterCallback);
    const auto entry = (Entry) GetProcAddress(lib, "VSTPluginMain");
    check(entry != nullptr, "VSTPluginMain is exported");
    AEffect* const fx = entry != nullptr ? entry(host) : nullptr;
    check(fx != nullptr && fx->magic == kEffectMagic, "It makes an effect");
    if (fx == nullptr)
        return 1;
    const auto call = [fx](int op, int index = 0, VstIntPtr value = 0, void* ptr = nullptr, float f = 0) { return fx->dispatcher(fx, op, index, value, ptr, f); };

    check(fx->uniqueID == CCONST('L', 'd', 'n', 'z'), "Its id is Ldnz, which saved projects look for");
    check(fx->numInputs == 2 && fx->numOutputs == 2, "Stereo in and out");
    check((fx->flags & effFlagsIsSynth) == 0, "An effect, not an instrument");
    call(effOpen);
    char name[256] {};
    call(effGetEffectName, 0, 0, name);
    check(std::strcmp(name, "Loudnalyzer") == 0, "Its name is Loudnalyzer");
    call(effSetSampleRate, 0, 0, nullptr, (float) rate);
    call(effSetBlockSize, 0, block);
    call(effMainsChanged, 0, 1);
    messages(200);
    check(toldLatency, "It tells the DAW that its latency has changed");
    for (const int direction : { 33, 34 })
    {
        struct { char label[64]; int flags, arrangement; char rest[256]; } left {}, right {};
        const bool both = call(direction, 0, 0, &left) == 1 && call(direction, 1, 0, &right) == 1;
        // 1: active, 2: the first of a stereo pair, 4: the arrangement counts, which is 1 for stereo
        check(both && left.flags == 7 && right.flags == 5 && left.arrangement == 1 && right.arrangement == 1,
              direction == 33 ? "Its inputs are a stereo pair" : "Its outputs are a stereo pair");
    }
    check(call(44, 0, 1) == 1 && call(44, 0, 0) == 1, "It takes the bypass of the DAW");

    void* fresh = nullptr;
    const auto freshSize = call(effGetChunk, 0, 0, &fresh);

    // A new Loudnalyzer listens: the same sound, only later.
    constexpr int blocks = 200;
    std::vector<float> in[2], out[2];
    // Noise, because a band with next to nothing in it is saved as empty.
    std::mt19937 random(1);
    std::uniform_real_distribution<float> noise(-0.1f, 0.1f);
    for (int c = 0; c < 2; ++c)
    {
        in[c].resize(blocks * block);
        out[c].resize(blocks * block);
        for (int i = 0; i < blocks * block; ++i)
            in[c][(size_t) i] = 0.2f * (float) std::sin(0.031 * i * (c + 1)) + noise(random);
    }
    now.sampleRate = rate;
    now.tempo = 120;
    now.flags = kVstTransportPlaying | kVstTempoValid;
    for (int b = 0; b < blocks; ++b)
    {
        now.samplePos = b / 4 * 4 * block;   // One position for some blocks: not every DAW tells it for each.
        float* ins[] = { in[0].data() + b * block, in[1].data() + b * block };
        float* outs[] = { out[0].data() + b * block, out[1].data() + b * block };
        fx->processReplacing(fx, ins, outs, block);
    }
    const int late = fx->initialDelay;
    std::printf("        latency %d samples\n", late);
    bool same = late > 0 && late < block * blocks / 2;
    for (int c = 0; same && c < 2; ++c)
        same = std::memcmp(in[c].data(), out[c].data() + late, sizeof(float) * (size_t) (blocks * block - late)) == 0;
    check(same, "Listen gives the same sound bit for bit, later by the latency it reports");

    // Until all of it is measured, or the next two states differ.
    void* state = nullptr;
    VstIntPtr size = 0;
    std::vector<char> last;
    for (int tries = 0; tries < 20; ++tries)
    {
        messages(500);
        size = call(effGetChunk, 0, 0, &state);
        std::vector<char> current((const char*) state, (const char*) state + size);
        if (current == last)
            break;
        last.swap(current);
    }
    check(size > 0 && state != nullptr, "It saves its state");
    check(size > freshSize + 100, "What it played was measured");
    if (size > 0 && state != nullptr)
    {
        std::vector<char> copy((const char*) state, (const char*) state + size);
        call(effSetChunk, 0, size, copy.data());
        void* again = nullptr;
        check(call(effGetChunk, 0, 0, &again) == size && std::memcmp(again, copy.data(), copy.size()) == 0, "It reads its state back");
    }

    const HWND window = CreateWindowW(L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 1300, 1000, nullptr, nullptr, nullptr, nullptr);
    ERect* r = nullptr;
    call(effEditGetRect, 0, 0, &r);
    call(effEditOpen, 0, 0, window);
    messages(500);
    call(effEditGetRect, 0, 0, &r);
    check(r != nullptr && r->right - r->left > 300 && r->bottom - r->top > 200, "Its window has a size");
    check(GetWindow(window, GW_CHILD) != nullptr, "Its window opens inside the one of the DAW");
    call(effEditClose);
    messages(100);
    check(GetWindow(window, GW_CHILD) == nullptr, "Its window closes");
    DestroyWindow(window);

    call(effMainsChanged, 0, 0);
    call(effClose);
    messages(100);
    check(FreeLibrary(lib) != 0, "It unloads");
    std::printf(failures == 0 ? "All checks passed\n" : "%d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}

#include "SongFiles.h"
#include "SongTags.h"
#include <juce_graphics/juce_graphics.h>
#include <lame.h>
#include <vector>

namespace norm
{
    namespace
    {
        constexpr const char* stoppedText = "Stopped";

        //==============================================================================
        /** ID3 version 2.3, which everything reads. MP3 starts with it, WAV and AIFF have it in a chunk. */
        juce::MemoryBlock makeId3(const FileOptions& o, const SongInfo& song)
        {
            juce::MemoryOutputStream frames;
            const auto frame = [&frames](const char* id, const juce::MemoryOutputStream& content)
            {
                frames.write(id, 4);
                frames.writeIntBigEndian((int) content.getDataSize());
                frames.writeShortBigEndian(0);
                frames.write(content.getData(), content.getDataSize());
            };
            const auto textFrame = [&frame](const char* id, const juce::String& value)
            {
                if (value.isEmpty())
                    return;
                juce::MemoryOutputStream content;
                content.writeByte(1);   // UTF-16 with a byte order mark
                content.write("\xff\xfe", 2);
                const auto utf16 = value.toUTF16();
                for (const auto* c = utf16.getAddress(); *c != 0; ++c)
                    content.writeShort((short) *c);
                content.writeShort(0);
                frame(id, content);
            };
            textFrame("TIT2", song.title);
            textFrame("TPE1", o.artist);
            textFrame("TALB", o.album);
            textFrame("TYER", o.year);
            textFrame("TRCK", juce::String(song.number) + "/" + juce::String(song.total));
            if (! o.artwork.data.isEmpty())
            {
                juce::MemoryOutputStream content;
                content.writeByte(0);
                content.writeString(o.artwork.mime);
                content.writeByte(3);   // front cover
                content.writeByte(0);   // no description
                content.write(o.artwork.data.getData(), o.artwork.data.getSize());
                frame("APIC", content);
            }

            juce::MemoryOutputStream tag;
            tag.write("ID3\x03\x00\x00", 6);
            const auto size = (juce::uint32) frames.getDataSize();
            for (int shift = 21; shift >= 0; shift -= 7)
                tag.writeByte((char) ((size >> shift) & 127));
            tag.write(frames.getData(), frames.getDataSize());
            return tag.getMemoryBlock();
        }

        /** Adds a chunk to the end of a finished WAV or AIFF. The sound in it is not touched. */
        bool appendId3(const juce::File& file, const juce::MemoryBlock& tag, bool aiff)
        {
            const auto size = file.getSize();
            const auto odd = [](auto n) { return (n & 1) != 0; };
            const auto total = size + (odd(size) ? 1 : 0) + 8 + (juce::int64) tag.getSize() + (odd(tag.getSize()) ? 1 : 0);
            juce::FileInputStream in(file);
            char id[4] {};
            if (! in.openedOk() || in.read(id, 4) != 4)
                return false;
            // Too long for the format: such a WAV has another header. It is fine without the tag.
            if (std::memcmp(id, aiff ? "FORM" : "RIFF", 4) != 0 || total - 8 > 0xffffffffLL)
                return true;

            juce::FileOutputStream out(file);   // opens at the end
            if (! out.openedOk())
                return false;
            if (odd(size))
                out.writeByte(0);
            const auto writeSize = [&](juce::uint32 n) { return aiff ? out.writeIntBigEndian((int) n) : out.writeInt((int) n); };
            auto ok = out.write(aiff ? "ID3 " : "id3 ", 4) && writeSize((juce::uint32) tag.getSize()) && out.write(tag.getData(), tag.getSize());
            if (odd(tag.getSize()))
                ok = out.writeByte(0) && ok;
            ok = ok && out.setPosition(4) && writeSize((juce::uint32) (total - 8));
            out.flush();
            return ok && out.getStatus().wasOk();
        }

        //==============================================================================
        /** JUCE writes FLAC without tags, so they are put between its header and the sound. */
        bool tagFlac(const juce::File& file, const FileOptions& o, const SongInfo& song)
        {
            juce::TemporaryFile temporary(file);
            {
                juce::FileInputStream in(file);
                juce::FileOutputStream out(temporary.getFile());
                char magic[4] {};
                if (! in.openedOk() || ! out.openedOk() || in.read(magic, 4) != 4 || std::memcmp(magic, "fLaC", 4) != 0)
                    return false;
                out.write(magic, 4);
                const auto writeBlock = [&out](int type, const void* data, size_t size, bool last)
                {
                    out.writeIntBigEndian((int) (((juce::uint32) (type | (last ? 128 : 0)) << 24) | (juce::uint32) size));
                    out.write(data, size);
                };
                for (auto last = false; ! last;)
                {
                    const auto header = (juce::uint32) in.readIntBigEndian();
                    last = (header >> 31) != 0;
                    const auto type = (int) ((header >> 24) & 127);
                    juce::MemoryBlock block;
                    const auto size = (juce::pointer_sized_int) (header & 0xffffff);
                    if (in.isExhausted() || (juce::pointer_sized_int) in.readIntoMemoryBlock(block, size) != size)
                        return false;
                    if (type != 4 && type != 1)   // comments are ours, padding is not needed
                        writeBlock(type, block.getData(), block.getSize(), false);
                }

                juce::StringArray comments;
                const auto add = [&comments](const char* key, const juce::String& value)
                {
                    if (value.isNotEmpty())
                        comments.add(juce::String(key) + "=" + value);
                };
                add("TITLE", song.title);
                add("ARTIST", o.artist);
                add("ALBUM", o.album);
                add("DATE", o.year);
                add("TRACKNUMBER", juce::String(song.number));
                add("TRACKTOTAL", juce::String(song.total));
                juce::MemoryOutputStream c;
                const auto writeText = [](juce::MemoryOutputStream& to, const juce::String& s, bool bigEndian)
                {
                    const auto bytes = (int) s.getNumBytesAsUTF8();
                    bigEndian ? to.writeIntBigEndian(bytes) : to.writeInt(bytes);
                    to.write(s.toRawUTF8(), (size_t) bytes);
                };
                writeText(c, "Loudnalyzer", false);
                c.writeInt(comments.size());
                for (const auto& s : comments)
                    writeText(c, s, false);
                const auto picture = ! o.artwork.data.isEmpty();
                writeBlock(4, c.getData(), c.getDataSize(), ! picture);
                if (picture)
                {
                    juce::MemoryOutputStream p;
                    p.writeIntBigEndian(3);   // front cover
                    writeText(p, o.artwork.mime, true);
                    p.writeIntBigEndian(0);   // no description
                    p.writeIntBigEndian(o.artwork.width);
                    p.writeIntBigEndian(o.artwork.height);
                    p.writeIntBigEndian(24);
                    p.writeIntBigEndian(0);
                    p.writeIntBigEndian((int) o.artwork.data.getSize());
                    p.write(o.artwork.data.getData(), o.artwork.data.getSize());
                    writeBlock(6, p.getData(), p.getDataSize(), true);
                }
                const auto left = in.getTotalLength() - in.getPosition();
                if (out.writeFromInputStream(in, -1) != left)
                    return false;
                out.flush();
                if (out.getStatus().failed())
                    return false;
            }
            return temporary.overwriteTargetFileWithTemporary();
        }

        //==============================================================================
        std::unique_ptr<juce::AudioFormatReader> openWav(const juce::File& file)
        {
            auto stream = file.createInputStream();
            return std::unique_ptr<juce::AudioFormatReader>(stream == nullptr ? nullptr : juce::WavAudioFormat().createReaderFor(stream.release(), true));
        }

        /** FLAC or AIFF: 24 bit at most, else the bits of the WAV. */
        juce::String writeLossless(const juce::File& wav, const juce::File& file, juce::AudioFormat& format, const std::function<bool(float)>& progress)
        {
            const auto failed = "Could not write " + file.getFullPathName();
            const auto reader = openWav(wav);
            auto stream = file.createOutputStream();
            if (reader == nullptr || stream == nullptr)
                return failed;
            const std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(), reader->sampleRate, reader->numChannels,
                                                                                          reader->bitsPerSample == 16 ? 16 : 24, {}, 5));
            if (writer == nullptr)
                return failed;
            stream.release();   // the writer owns it now
            for (juce::int64 at = 0; at < reader->lengthInSamples;)
            {
                if (! progress((float) at / (float) reader->lengthInSamples))
                    return stoppedText;
                const auto n = juce::jmin((juce::int64) 1 << 17, reader->lengthInSamples - at);
                if (! writer->writeFromAudioReader(*reader, at, n))
                    return failed;
                at += n;
            }
            return {};
        }

        juce::String writeMp3(const juce::File& wav, const juce::File& file, const juce::MemoryBlock& tag, const std::function<bool(float)>& progress)
        {
            const auto failed = "Could not write " + file.getFullPathName();
            const auto reader = openWav(wav);
            juce::FileOutputStream out(file);
            const std::unique_ptr<lame_global_flags, int (*)(lame_t)> lame(lame_init(), lame_close);
            if (reader == nullptr || ! out.openedOk() || lame == nullptr)
                return failed;

            const auto channels = (int) reader->numChannels, rate = juce::roundToInt(reader->sampleRate);
            lame_set_num_channels(lame.get(), channels);
            lame_set_in_samplerate(lame.get(), rate);
            // MP3 knows nothing above 48 kHz.
            lame_set_out_samplerate(lame.get(), rate == 32000 || rate % 11025 != 0 ? (rate == 32000 ? 32000 : 48000) : 44100);
            lame_set_mode(lame.get(), channels == 1 ? MONO : JOINT_STEREO);
            lame_set_brate(lame.get(), 320);
            lame_set_quality(lame.get(), 2);
            lame_set_bWriteVbrTag(lame.get(), 1);   // tells players the exact length, for gapless albums
            lame_set_write_id3tag_automatic(lame.get(), 0);
            if (lame_init_params(lame.get()) < 0 || ! out.write(tag.getData(), tag.getSize()))
                return failed;

            constexpr int blockSize = 16384;
            juce::AudioBuffer<float> block(2, blockSize);
            std::vector<unsigned char> bytes((size_t) (blockSize * 5 + 7200));
            for (juce::int64 at = 0; at < reader->lengthInSamples;)
            {
                if (! progress((float) at / (float) reader->lengthInSamples))
                    return stoppedText;
                const auto n = (int) juce::jmin((juce::int64) blockSize, reader->lengthInSamples - at);
                if (! reader->read(&block, 0, n, at, true, true))
                    return failed;
                const auto size = lame_encode_buffer_ieee_float(lame.get(), block.getReadPointer(0), block.getReadPointer(channels - 1), n, bytes.data(), (int) bytes.size());
                if (size < 0 || ! out.write(bytes.data(), (size_t) size))
                    return failed;
                at += n;
            }
            const auto rest = lame_encode_flush(lame.get(), bytes.data(), (int) bytes.size());
            if (rest < 0 || ! out.write(bytes.data(), (size_t) rest))
                return failed;
            // The first frame was left empty for the length, which is known only now.
            const auto size = lame_get_lametag_frame(lame.get(), bytes.data(), bytes.size());
            if (size > 0 && size <= bytes.size() && ! (out.setPosition((juce::int64) tag.getSize()) && out.write(bytes.data(), size)))
                return failed;
            out.flush();
            return out.getStatus().wasOk() ? juce::String() : failed;
        }

        juce::String makeLegal(juce::String s)
        {
            s = s.replaceCharacters("/\\:|\"", "----'").removeCharacters("*?<>");
            juce::String out;
            for (auto c = s.getCharPointer(); ! c.isEmpty(); ++c)
                if (*c >= 32 && *c != 127)
                    out << juce::String::charToString(*c);
            out = out.substring(0, 120).trim();
            // Windows keeps these for devices, whatever ending follows.
            const auto stem = out.upToFirstOccurrenceOf(".", false, false).trim().toUpperCase();
            if (juce::StringArray { "CON", "PRN", "AUX", "NUL" }.contains(stem)
                || (stem.length() == 4 && (stem.startsWith("COM") || stem.startsWith("LPT")) && juce::CharacterFunctions::isDigit(stem[3])))
                out = "_" + out;
            return out;
        }
    }

    //==============================================================================
    Artwork loadArtwork(const juce::File& file)
    {
        Artwork a;
        if (file.hasFileExtension("wav;aif;aiff;flac"))
            readSongTags(file, &a.data);
        else
            file.loadFileAsData(a.data);
        const auto image = a.data.isEmpty() ? juce::Image() : juce::ImageFileFormat::loadFrom(a.data.getData(), a.data.getSize());
        if (! image.isValid())
            return {};
        a.width = image.getWidth();
        a.height = image.getHeight();

        juce::MemoryInputStream in(a.data, false);
        const auto isJpeg = juce::JPEGImageFormat().canUnderstand(in);
        in.setPosition(0);
        const auto isPng = juce::PNGImageFormat().canUnderstand(in);
        constexpr size_t tooBig = 8 * 1024 * 1024;   // it goes into every file, and FLAC allows 16 MB
        if ((isJpeg || isPng) && a.data.getSize() <= tooBig)
        {
            a.mime = isJpeg ? "image/jpeg" : "image/png";
            return a;
        }

        const auto scale = juce::jmin(1.0, 3000.0 / juce::jmax(a.width, a.height));
        a.width = juce::jmax(1, juce::roundToInt(a.width * scale));
        a.height = juce::jmax(1, juce::roundToInt(a.height * scale));
        juce::Image flat(juce::Image::RGB, a.width, a.height, true, juce::SoftwareImageType());
        {
            juce::Graphics g(flat);
            g.fillAll(juce::Colours::white);   // JPEG has no transparency
            g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
            g.drawImage(image, flat.getBounds().toFloat());
        }
        juce::MemoryOutputStream out;
        juce::JPEGImageFormat jpeg;
        jpeg.setQuality(0.9f);
        if (! jpeg.writeImageToStream(flat, out))
            return {};
        a.data = out.getMemoryBlock();
        a.mime = "image/jpeg";
        return a;
    }

    juce::String makeFileName(const FileOptions& o, const SongInfo& song)
    {
        struct Part { bool isField; juce::String text; };
        std::vector<Part> parts;
        const auto literal = [&parts](juce::juce_wchar c)
        {
            if (parts.empty() || parts.back().isField)
                parts.push_back({ false, {} });
            parts.back().text << juce::String::charToString(c);
        };
        const auto pattern = o.pattern.trim().isEmpty() ? juce::String(FileOptions::defaultPattern) : o.pattern;
        for (int i = 0; i < pattern.length(); ++i)
        {
            const juce::juce_wchar c = pattern[i], next = c == '%' ? pattern[i + 1] : 0;
            const auto digits = juce::jmax(2, juce::String(song.total).length());
            juce::String value;
            switch (next)
            {
                case 'n': value = juce::String(song.number).paddedLeft('0', digits); break;
                case 'N': value = juce::String(song.total); break;
                case 't': value = song.title.trim().isEmpty() ? "Track " + juce::String(song.number) : song.title.trim(); break;
                case 'a': value = o.artist.trim(); break;
                case 'b': value = o.album.trim(); break;
                case 'Y':
                case 'y': value = o.year.trim(); break;
                case 'f': value = song.source.trim(); break;
                case '%': literal('%'); ++i; continue;
                default:  literal(c); continue;   // not one of ours: as it was typed
            }
            parts.push_back({ true, value });
            ++i;
        }

        static const juce::String separators(" -_.,");
        auto somethingMissing = false;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (! parts[i].isField || parts[i].text.isNotEmpty())
                continue;
            somethingMissing = true;
            auto* before = i > 0 && ! parts[i - 1].isField ? &parts[i - 1].text : nullptr;
            auto* after = i + 1 < parts.size() && ! parts[i + 1].isField ? &parts[i + 1].text : nullptr;
            if (before != nullptr && after != nullptr
                && ((before->endsWithChar('(') && after->startsWithChar(')')) || (before->endsWithChar('[') && after->startsWithChar(']'))))
            {
                *before = before->dropLastCharacters(1).trimEnd();
                *after = after->substring(1);
            }
            else if (after != nullptr)
                *after = after->trimCharactersAtStart(separators);
        }
        juce::String name;
        for (const auto& p : parts)
            name << p.text;
        if (somethingMissing)
            name = name.trimCharactersAtStart(separators).trimCharactersAtEnd(separators);
        name = makeLegal(name);
        return name.isEmpty() ? juce::String(song.number).paddedLeft('0', 2) : name;
    }

    juce::String finishSong(const juce::File& wav, const FileOptions& o, const SongInfo& song, const std::function<bool(float)>& progress)
    {
        // Roughly how long each takes.
        const auto aiffShare = o.aiff ? 1.0f : 0.0f, flacShare = o.flac ? 3.0f : 0.0f, mp3Share = o.mp3 ? 12.0f : 0.0f;
        const auto all = juce::jmax(1.0f, aiffShare + flacShare + mp3Share);
        auto done = 0.0f;
        const auto part = [&](float share) { return [&progress, &done, all, share](float x) { return progress((done + x * share) / all); }; };
        const auto tag = makeId3(o, song);
        const auto failed = [](const juce::File& f) { return "Could not write the tags of " + f.getFullPathName(); };

        if (o.aiff)
        {
            const auto file = wav.withFileExtension("aiff");
            juce::AiffAudioFormat format;
            if (const auto error = writeLossless(wav, file, format, part(aiffShare)); error.isNotEmpty())
                return error;
            if (! appendId3(file, tag, true))
                return failed(file);
            done += aiffShare;
        }
        if (o.flac)
        {
            const auto file = wav.withFileExtension("flac");
            juce::FlacAudioFormat format;
            if (const auto error = writeLossless(wav, file, format, part(flacShare)); error.isNotEmpty())
                return error;
            if (! tagFlac(file, o, song))
                return failed(file);
            done += flacShare;
        }
        if (o.mp3)
        {
            if (const auto error = writeMp3(wav, wav.withFileExtension("mp3"), tag, part(mp3Share)); error.isNotEmpty())
                return error;
        }
        // Only when there is something to say: a plain copy stays plain.
        if (song.title.isNotEmpty() || o.artist.isNotEmpty() || o.album.isNotEmpty() || o.year.isNotEmpty() || ! o.artwork.data.isEmpty())
            if (! appendId3(wav, tag, false))
                return failed(wav);
        return {};
    }
}

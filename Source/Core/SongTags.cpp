#include "SongTags.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace norm
{
    namespace
    {
        constexpr juce::int64 largestText = 100000, largestPicture = 64 * 1024 * 1024;

        struct Found
        {
            SongTags tags;
            juce::MemoryBlock* picture;
            bool isFront = false;
        };

        juce::uint32 bigEndian(const void* p) { return juce::ByteOrder::bigEndianInt(p); }

        /** Seven bits in each byte. */
        juce::uint32 syncSafe(const juce::uint8* p) { return ((juce::uint32) (p[0] & 127) << 21) | ((juce::uint32) (p[1] & 127) << 14) | ((juce::uint32) (p[2] & 127) << 7) | (p[3] & 127u); }

        bool readBlock(juce::InputStream& in, juce::int64 size, juce::MemoryBlock& to)
        {
            to.reset();
            return size > 0 && in.readIntoMemoryBlock(to, (juce::pointer_sized_int) size) == (size_t) size;
        }

        /** The text of a frame up to its first zero. Tags of version 2.4 may hold several texts. */
        juce::String decode(int encoding, const juce::uint8* data, size_t size)
        {
            if (encoding == 1 || encoding == 2)
            {
                auto swapped = encoding == 2;
                if (size >= 2 && ((data[0] == 0xff && data[1] == 0xfe) || (data[0] == 0xfe && data[1] == 0xff)))
                {
                    swapped = data[0] == 0xfe;
                    data += 2;
                    size -= 2;
                }
                std::vector<juce::CharPointer_UTF16::CharType> units;
                for (size_t i = 0; i + 1 < size; i += 2)
                {
                    const auto unit = (juce::uint16) (swapped ? (data[i] << 8) | data[i + 1] : (data[i + 1] << 8) | data[i]);
                    if (unit == 0)
                        break;
                    units.push_back((juce::CharPointer_UTF16::CharType) unit);
                }
                units.push_back(0);
                if (! juce::CharPointer_UTF16::isValidString(units.data(), (int) (units.size() * 2)))
                    return {};
                return juce::String(juce::CharPointer_UTF16(units.data())).trim();
            }
            const auto* end = std::find(data, data + size, (juce::uint8) 0);
            const auto length = (int) (end - data);
            if (encoding == 3)
                return juce::CharPointer_UTF8::isValidString((const char*) data, length) ? juce::String::fromUTF8((const char*) data, length).trim() : juce::String();
            juce::String latin;
            for (auto* p = data; p != end; ++p)
                latin << (juce::juce_wchar) *p;
            return latin.trim();
        }

        juce::String yearOf(const juce::String& date)
        {
            const auto year = date.substring(0, 4);
            return year.length() == 4 && year.containsOnly("0123456789") ? year : juce::String();
        }

        void usePicture(Found& found, int type, const void* data, size_t size)
        {
            if (size == 0)
                return;
            constexpr int front = 3;
            if (found.picture != nullptr && (! found.tags.hasPicture || (type == front && ! found.isFront)))
            {
                found.picture->replaceAll(data, size);
                found.isFront = type == front;
            }
            found.tags.hasPicture = true;
        }

        /** Some writers put a zero after every 255, so that old players do not take it for sound. */
        void joinAgain(juce::MemoryBlock& block)
        {
            juce::MemoryBlock joined;
            const auto* d = static_cast<const juce::uint8*>(block.getData());
            const auto size = block.getSize();
            joined.ensureSize(size);
            size_t used = 0;
            for (size_t i = 0; i < size; ++i)
                if (! (i > 0 && d[i] == 0 && d[i - 1] == 0xff))
                    joined[used++] = (char) d[i];
            joined.setSize(used);
            block = std::move(joined);
        }

        void readPictureFrame(const juce::MemoryBlock& block, Found& found)
        {
            const auto* d = static_cast<const juce::uint8*>(block.getData());
            const auto size = block.getSize();
            size_t at = 1;
            while (at < size && d[at] != 0)   // the kind of picture: loadArtwork looks at the picture itself
                ++at;
            if (at + 2 >= size)
                return;
            const auto type = (int) d[at + 1];
            const auto wide = d[0] == 1 || d[0] == 2;
            at += 2;
            // The description, which ends with a zero of the size of its letters.
            while (at + (wide ? 1 : 0) < size && (d[at] != 0 || (wide && d[at + 1] != 0)))
                at += wide ? 2 : 1;
            at += wide ? 2 : 1;
            if (at < size)
                usePicture(found, type, d + at, size - at);
        }

        void readFrames(juce::InputStream& in, juce::int64 end, int version, Found& found)
        {
            while (in.getPosition() + 10 < end)
            {
                juce::uint8 head[10];
                if (in.read(head, 10) != 10 || head[0] == 0)   // zeros fill the rest
                    return;
                const auto id = juce::String((const char*) head, 4);
                const auto size = (juce::int64) (version == 4 && ((head[4] | head[5] | head[6] | head[7]) & 128) == 0 ? syncSafe(head + 4) : bigEndian(head + 4));
                const auto next = in.getPosition() + size;
                if (next > end)
                    return;
                const auto packed = (head[9] & (version == 4 ? 0x0c : 0xc0)) != 0;   // compressed or encrypted
                const auto isPicture = id == "APIC";
                const auto wanted = isPicture || id == "TIT2" || id == "TPE1" || id == "TALB" || id == "TYER" || id == "TDRC" || id == "TRCK";
                if (wanted && ! packed && isPicture && found.picture == nullptr)
                    found.tags.hasPicture = found.tags.hasPicture || size > 0;
                else if (wanted && ! packed && size > 0 && size <= (isPicture ? largestPicture : largestText))
                {
                    juce::MemoryBlock block;
                    if (! readBlock(in, size, block))
                        return;
                    if (version == 4 && (head[9] & 2) != 0)
                        joinAgain(block);
                    if (version == 4 && (head[9] & 1) != 0)
                        block.removeSection(0, 4);   // its length once more
                    if (isPicture)
                        readPictureFrame(block, found);
                    else if (block.getSize() > 1)
                    {
                        const auto* d = static_cast<const juce::uint8*>(block.getData());
                        const auto text = decode(d[0], d + 1, block.getSize() - 1);
                        auto& t = found.tags;
                        if (id == "TIT2")      t.title = text;
                        else if (id == "TPE1") t.artist = text;
                        else if (id == "TALB") t.album = text;
                        else if (id == "TRCK") t.number = juce::jlimit(0, 9999, text.getIntValue());
                        else                   t.year = yearOf(text);
                    }
                }
                if (! in.setPosition(next))
                    return;
            }
        }

        void readId3(juce::InputStream& in, juce::int64 end, Found& found)
        {
            juce::uint8 head[10];
            if (in.read(head, 10) != 10 || std::memcmp(head, "ID3", 3) != 0 || (head[3] != 3 && head[3] != 4))
                return;
            const auto version = (int) head[3];
            end = juce::jmin(end, in.getPosition() + (juce::int64) syncSafe(head + 6));
            const auto skipExtension = [version](juce::InputStream& s)
            {
                juce::uint8 size[4];
                if (s.read(size, 4) == 4)
                    s.skipNextBytes(version == 4 ? juce::jmax(0, (int) syncSafe(size) - 4) : (juce::int64) bigEndian(size));
            };
            const auto extended = (head[5] & 0x40) != 0;
            if (version == 3 && (head[5] & 0x80) != 0)
            {
                juce::MemoryBlock all;
                if (end - in.getPosition() > largestPicture || ! readBlock(in, end - in.getPosition(), all))
                    return;
                joinAgain(all);
                juce::MemoryInputStream joined(all, false);
                if (extended)
                    skipExtension(joined);
                readFrames(joined, joined.getTotalLength(), version, found);
                return;
            }
            if (extended)
                skipExtension(in);
            readFrames(in, end, version, found);
        }

        /** WAV, also the long kind, and AIFF. */
        void readChunks(juce::InputStream& in, bool aiff, Found& found)
        {
            const auto total = in.getTotalLength();
            juce::int64 longData = 0;
            in.setPosition(12);
            while (in.getPosition() + 8 <= total)
            {
                char id[4];
                if (in.read(id, 4) != 4)
                    return;
                auto size = (juce::int64) (juce::uint32) (aiff ? in.readIntBigEndian() : in.readInt());
                const auto start = in.getPosition();
                if (std::memcmp(id, "ds64", 4) == 0 && size >= 16)
                {
                    in.skipNextBytes(8);
                    longData = in.readInt64();
                }
                else if (std::memcmp(id, "data", 4) == 0 && size == 0xffffffffLL)
                    size = longData;
                else if (std::memcmp(id, "id3 ", 4) == 0 || std::memcmp(id, "ID3 ", 4) == 0)
                    readId3(in, juce::jmin(total, start + size), found);
                if (size < 0 || size > total - start || ! in.setPosition(start + size + (size & 1)))
                    return;
            }
        }

        void readComments(const juce::MemoryBlock& block, Found& found)
        {
            juce::MemoryInputStream in(block, false);
            const auto readText = [&in](juce::String& s)
            {
                const auto size = in.readInt();
                if (size < 0 || size > in.getNumBytesRemaining())
                    return false;
                juce::MemoryBlock text;
                if (size > 0 && ! readBlock(in, size, text))
                    return false;
                s = decode(3, static_cast<const juce::uint8*>(text.getData()), text.getSize());
                return true;
            };
            juce::String s;
            if (! readText(s))   // who wrote it
                return;
            for (auto left = in.readInt(); left > 0 && ! in.isExhausted() && readText(s); --left)   // a damaged one may claim billions
            {
                const auto key = s.upToFirstOccurrenceOf("=", false, false).toUpperCase();
                const auto value = s.fromFirstOccurrenceOf("=", false, false).trim();
                auto& t = found.tags;
                if (key == "TITLE")            t.title = value;
                else if (key == "ARTIST")      t.artist = value;
                else if (key == "ALBUM")       t.album = value;
                else if (key == "DATE")        t.year = yearOf(value);
                else if (key == "TRACKNUMBER") t.number = juce::jlimit(0, 9999, value.getIntValue());
            }
        }

        void readFlacPicture(const juce::MemoryBlock& block, Found& found)
        {
            juce::MemoryInputStream in(block, false);
            const auto type = in.readIntBigEndian();
            for (int i = 0; i < 2; ++i)   // its kind, and a description
            {
                const auto size = in.readIntBigEndian();
                if (size < 0 || size > in.getNumBytesRemaining())
                    return;
                in.skipNextBytes(size);
            }
            in.skipNextBytes(16);
            const auto size = in.readIntBigEndian();
            if (size > 0 && size <= in.getNumBytesRemaining())
                usePicture(found, type, static_cast<const char*>(block.getData()) + in.getPosition(), (size_t) size);
        }

        void readFlac(juce::InputStream& in, Found& found)
        {
            in.setPosition(4);
            for (auto last = false; ! last && in.getPosition() + 4 <= in.getTotalLength();)
            {
                const auto header = (juce::uint32) in.readIntBigEndian();
                last = (header >> 31) != 0;
                const auto type = (int) ((header >> 24) & 127);
                const auto next = in.getPosition() + (juce::int64) (header & 0xffffff);
                if (next > in.getTotalLength())
                    return;
                juce::MemoryBlock block;
                if (type == 6 && found.picture == nullptr)
                    found.tags.hasPicture = true;
                else if ((type == 4 || type == 6) && readBlock(in, next - in.getPosition(), block))
                    type == 4 ? readComments(block, found) : readFlacPicture(block, found);
                if (! in.setPosition(next))
                    return;
            }
        }
    }

    SongTags readSongTags(const juce::File& file, juce::MemoryBlock* picture)
    {
        juce::FileInputStream stream(file);
        if (! stream.openedOk())
            return {};
        juce::BufferedInputStream in(stream, 8192);
        return readSongTags(in, picture);
    }

    SongTags readSongTags(juce::InputStream& in, juce::MemoryBlock* picture)
    {
        Found found { {}, picture };
        char id[4] {};
        in.read(id, 4);
        const auto is = [&id](const char* name) { return std::memcmp(id, name, 4) == 0; };
        if (is("fLaC"))
            readFlac(in, found);
        else if (is("RIFF") || is("RF64") || is("FORM"))
            readChunks(in, is("FORM"), found);
        return found.tags;
    }
}

#include "PdfReport.h"
#include <cmath>

using namespace norm;

namespace
{
    constexpr int ink = 0x1c2230, soft = 0x5a6478, hair = 0xd5dae3, shade = 0xf4f6f9, blue = 0x0b7f95, paleBlue = 0x9fd3dd, orange = 0xb36b00, alarm = 0xc22f34;

    // Widths of the fonts every PDF reader brings, from space to tilde, in 1/1000 of the size.
    constexpr short plainWidths[] = {
        278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556,
        1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556,
        333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584 };
    constexpr short boldWidths[] = {
        278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 333, 333, 584, 584, 584, 611,
        975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 333, 278, 333, 584, 556,
        333, 556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889, 611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500, 389, 280, 389, 584 };
    static_assert(std::size(plainWidths) == 95 && std::size(boldWidths) == 95, "one width for each letter from space to tilde");

    /** What the fonts have letters for. AI services like typographic signs. */
    juce::String printable(const juce::String& s)
    {
        juce::String out;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            switch (c)
            {
                case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: out << "-"; break;
                case 0x2018: case 0x2019: out << "'"; break;
                case 0x201c: case 0x201d: out << "\""; break;
                case 0x2022: out << "-"; break;
                case 0x2026: out << "..."; break;
                case 0x2192: out << "->"; break;
                case 0x2264: out << "<="; break;
                case 0x2265: out << ">="; break;
                case 0x2248: out << "~"; break;
                case 0x202f: case 0x2009: case 0x00a0: case '\t': out << " "; break;
                default:
                    if ((c >= 32 && c < 127) || (c >= 0xa1 && c <= 0xff))
                        out << juce::String::charToString(c);
                    else if (c > 127)
                        out << "?";
            }
        }
        return out;
    }

    /** A PDF of lines, rectangles and text. y runs down from the top of the page, in points. */
    class Pdf
    {
    public:
        static constexpr float width = 595.0f, height = 842.0f;

        void addPage() { pages.add({}); }
        int getNumPages() const { return pages.size(); }
        void selectPage(int page) { current = page; }

        static float widthOf(const juce::String& s, float size, bool bold)
        {
            auto sum = 0;
            for (auto p = s.getCharPointer(); ! p.isEmpty();)
            {
                const auto c = (int) p.getAndAdvance();
                sum += c >= 32 && c < 127 ? (bold ? boldWidths : plainWidths)[c - 32] : bold ? 611 : 556;
            }
            return (float) sum * size * 0.001f;
        }

        /** y is the line the letters stand on. */
        void text(const juce::String& raw, float x, float y, float size, int colour, bool bold = false, juce::Justification place = juce::Justification::left)
        {
            const auto s = printable(raw);
            if (place != juce::Justification::left)
                x -= widthOf(s, size, bold) * (place == juce::Justification::right ? 1.0f : 0.5f);
            juce::String escaped;
            for (auto p = s.getCharPointer(); ! p.isEmpty();)
            {
                const auto c = (int) p.getAndAdvance();
                if (c == '(' || c == ')' || c == '\\' || c > 126)
                    escaped << "\\" << (c >> 6) << ((c >> 3) & 7) << (c & 7);
                else
                    escaped << juce::String::charToString((juce::juce_wchar) c);
            }
            page() << rgb(colour) << "rg BT /" << (bold ? "B" : "R") << " " << number(size) << "Tf " << at(x, y) << "Td (" << escaped << ") Tj ET\n";
        }

        void fill(float x, float y, float w, float h, int colour) { page() << rgb(colour) << "rg " << at(x, y + h) << number(w) << number(h) << "re f\n"; }

        void line(const std::vector<juce::Point<float>>& points, int colour, float thickness, bool dashed = false)
        {
            if (points.size() < 2)
                return;
            auto& p = page();
            p << rgb(colour) << "RG " << number(thickness) << "w 1 j " << (dashed ? "[3 3] 0 d " : "[] 0 d ");
            for (size_t i = 0; i < points.size(); ++i)
                p << at(points[i].x, points[i].y) << (i == 0 ? "m " : "l ");
            p << "S\n";
        }

        /** Lines no wider than this. A word that is longer gets a line of its own. */
        static juce::StringArray wrap(const juce::String& raw, float space, float size, bool bold)
        {
            juce::StringArray lines;
            for (const auto& paragraph : juce::StringArray::fromLines(raw.trim()))
            {
                juce::String line;
                for (const auto& word : juce::StringArray::fromTokens(printable(paragraph), " ", {}))
                {
                    if (word.isEmpty())
                        continue;
                    const auto longer = line.isEmpty() ? word : line + " " + word;
                    if (line.isNotEmpty() && widthOf(longer, size, bold) > space)
                    {
                        lines.add(line);
                        line = word;
                    }
                    else
                        line = longer;
                }
                lines.add(line);
            }
            return lines;
        }

        static juce::String shorten(const juce::String& raw, float space, float size, bool bold)
        {
            auto s = printable(raw);
            if (widthOf(s, size, bold) <= space)
                return s;
            while (s.isNotEmpty() && widthOf(s + "..", size, bold) > space)
                s = s.dropLastCharacters(1);
            return s.trimEnd() + "..";
        }

        juce::MemoryBlock finish(const juce::String& title) const
        {
            juce::MemoryOutputStream out;
            std::vector<juce::int64> places;
            const auto begin = [&] { places.push_back(out.getPosition()); out << (int) places.size() << " 0 obj\n"; };
            out << "%PDF-1.4\n%";
            for (const auto byte : { 0xe2, 0xe3, 0xcf, 0xd3 })   // tells programs that this is not a text file
                out.writeByte((char) byte);
            out << "\n";
            begin();
            out << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
            begin();
            out << "<< /Type /Pages /Count " << pages.size() << " /Kids [";
            for (int i = 0; i < pages.size(); ++i)
                out << 6 + 2 * i << " 0 R ";
            out << "] >>\nendobj\n";
            for (const auto* font : { "Helvetica", "Helvetica-Bold" })
            {
                begin();
                out << "<< /Type /Font /Subtype /Type1 /BaseFont /" << font << " /Encoding /WinAnsiEncoding >>\nendobj\n";
            }
            begin();
            out << "<< /Producer (Loudnalyzer) /Title <FEFF";
            const auto utf16 = title.toUTF16();
            for (auto* p = utf16.getAddress(); *p != 0; ++p)
                out << juce::String::toHexString((int) (juce::uint16) *p).paddedLeft('0', 4);
            out << "> >>\nendobj\n";
            for (const auto& content : pages)
            {
                begin();
                out << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /R 3 0 R /B 4 0 R >> >> /Contents "
                    << (int) places.size() + 1 << " 0 R >>\nendobj\n";
                juce::MemoryOutputStream packed;
                {
                    juce::GZIPCompressorOutputStream zip(packed);
                    zip.write(content.toRawUTF8(), content.getNumBytesAsUTF8());
                }
                begin();
                out << "<< /Filter /FlateDecode /Length " << (int) packed.getDataSize() << " >>\nstream\n";
                out.write(packed.getData(), packed.getDataSize());
                out << "\nendstream\nendobj\n";
            }
            const auto table = out.getPosition();
            out << "xref\n0 " << (int) places.size() + 1 << "\n0000000000 65535 f \n";
            for (const auto place : places)
                out << juce::String(place).paddedLeft('0', 10) << " 00000 n \n";
            out << "trailer\n<< /Size " << (int) places.size() + 1 << " /Root 1 0 R /Info 5 0 R >>\nstartxref\n" << juce::String(table) << "\n%%EOF\n";
            return out.getMemoryBlock();
        }

    private:
        static juce::String number(float v) { return juce::String(v, 2) + " "; }
        static juce::String at(float x, float y) { return number(x) + number(height - y); }
        static juce::String rgb(int c) { return number((float) ((c >> 16) & 255) / 255.0f) + number((float) ((c >> 8) & 255) / 255.0f) + number((float) (c & 255) / 255.0f); }
        juce::String& page() { return pages.getReference(current); }

        juce::StringArray pages;
        int current = 0;
    };

    //==============================================================================
    struct Report
    {
        static constexpr float left = 40.0f, right = Pdf::width - 40.0f, top = 44.0f, bottom = Pdf::height - 50.0f;

        const AlbumView& view;
        const Settings& settings;
        const ReportTexts& texts;
        Pdf pdf {};
        float y = 0.0f;   // everything above it is used

        void newPage()
        {
            pdf.addPage();
            pdf.selectPage(pdf.getNumPages() - 1);
            y = top;
        }
        void need(float space)
        {
            if (y + space > bottom)
                newPage();
        }

        void paragraph(const juce::String& s, float size, int colour, bool bold = false, float indent = 0.0f)
        {
            for (const auto& l : Pdf::wrap(s, right - left - indent, size, bold))
            {
                need(size * 1.35f);
                y += size * 1.35f;
                pdf.text(l, left + indent, y - size * 0.3f, size, colour, bold);
            }
        }

        juce::String titleOf(int track) const { return texts.titles[track].trim(); }

        static juce::String level(float db) { return db <= silenceDb + 0.5f ? juce::String("-") : juce::String(db, 1); }
        static juce::String withSign(float db) { return (db >= 0.05f ? "+" : "") + juce::String(std::abs(db) < 0.05f ? 0.0f : db, 1); }

        //==============================================================================
        void head()
        {
            pdf.text("LOUDNALYZER REPORT", left, y + 8.0f, 8.0f, blue, true);
            pdf.text(texts.date, right, y + 8.0f, 8.0f, soft, false, juce::Justification::right);
            y += 34.0f;
            pdf.text(Pdf::shorten(texts.album.isNotEmpty() ? texts.album : view.album.single && titleOf(0).isNotEmpty() ? titleOf(0) : juce::String(view.album.single ? "Single" : "Album"), right - left, 22.0f, true), left, y, 22.0f, ink, true);
            if (texts.artist.isNotEmpty())
            {
                y += 17.0f;
                pdf.text(Pdf::shorten(texts.artist, right - left, 12.0f, false), left, y, 12.0f, soft);
            }
            y += 10.0f;

            juce::StringArray on;
            for (const auto& [isOn, name] : { std::pair(settings.edgeFilters, "Low and high cut"), std::pair(settings.multiband, "Multiband"), std::pair(settings.glue, "Glue"),
                                              std::pair(settings.peakControl, "Peak control"), std::pair(settings.upward, "Upward compression"),
                                              std::pair(settings.monoRepair, "Mono repair"), std::pair(settings.toneMatch, "Tone match") })
                if (isOn)
                    on.add(name);
            const auto& album = view.album;
            paragraph("Target " + juce::String(album.usedTarget, 1) + " LUFS, ceiling " + juce::String(settings.ceilingDb, 1) + " dBTP. "
                          + (on.isEmpty() ? juce::String("Only gain.") : "Switched on: " + on.joinIntoString(", ") + "."), 9.0f, soft);
            paragraph(album.single ? juce::String(album.commonLufs < album.usedTarget - 0.05f ? "The song cannot reach the target. It can reach " + juce::String(album.commonLufs, 1) + " LUFS."
                                                                                              : juce::String("The song reaches the target under the ceiling."))
                      : album.commonLufs < album.usedTarget - 0.05f
                          ? "Not all tracks reach the target. All of them can reach " + juce::String(album.commonLufs, 1) + " LUFS."
                          : juce::String("All tracks reach the target under the ceiling."), 9.0f, ink, true);
            y += 8.0f;
        }

        /** Time marks at a round distance. */
        void timeAxis(juce::Rectangle<float> area, double length)
        {
            auto every = 3600.0;
            for (const auto step : { 5.0, 10.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1200.0 })
                if (length / step <= 8.0)
                {
                    every = step;
                    break;
                }
            for (auto t = 0.0; t <= length; t += every)
            {
                const auto x = area.getX() + (float) (t / length) * area.getWidth();
                pdf.fill(x, area.getY(), 0.4f, area.getHeight(), hair);
                pdf.text(formatTime(t), x, area.getBottom() + 8.0f, 6.0f, soft, false, juce::Justification::centred);
            }
        }

        /** Loudness over 3 s, about two points for each point of the page. */
        void loudness(juce::Rectangle<float> area, double from, double to, float topDb, float rangeDb, int colour)
        {
            const auto first = juce::jlimit(0, (int) view.loudness.size(), juce::roundToInt(from / frameSeconds));
            const auto last = juce::jlimit(first, (int) view.loudness.size(), juce::roundToInt(to / frameSeconds));
            const auto step = juce::jmax(1, (int) ((float) (last - first) / (area.getWidth() * 2.0f)));
            std::vector<juce::Point<float>> points;
            auto sum = 0.0;
            for (int i = first; i < last; ++i)
            {
                sum += dbToPower(view.loudness[(size_t) i]);
                if (i - first >= 30)
                    sum -= dbToPower(view.loudness[(size_t) (i - 30)]);
                if ((i - first) % step != 0)
                    continue;
                const auto db = (float) (10.0 * std::log10(juce::jmax(1.0e-10, sum / juce::jmin(30, i - first + 1))));
                points.push_back({ area.getX() + (float) ((i * frameSeconds - from) / (to - from)) * area.getWidth(),
                                   juce::jmap(juce::jlimit(topDb - rangeDb, topDb, db), topDb - rangeDb, topDb, area.getBottom(), area.getY()) });
            }
            pdf.line(points, colour, 0.9f);
        }

        void overview()
        {
            const auto& tracks = view.album.tracks;
            const juce::Rectangle<float> area(left, y + 12.0f, right - left, 64.0f);
            const auto from = tracks.front().stats.start, to = juce::jmax(from + 1.0, tracks.back().stats.end);
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                const auto& t = tracks[i].stats;
                const auto x = left + (float) ((t.start - from) / (to - from)) * area.getWidth(), w = (float) ((t.end - t.start) / (to - from)) * area.getWidth();
                pdf.fill(x, area.getY(), w, area.getHeight(), shade);
                pdf.text(juce::String((int) i + 1), x + w * 0.5f, area.getY() - 3.0f, 7.0f, soft, true, juce::Justification::centred);
                loudness(area.withX(x).withWidth(w), t.start, t.end, 0.0f, 45.0f, blue);
            }
            const auto target = juce::jmap(view.album.usedTarget, -45.0f, 0.0f, area.getBottom(), area.getY());
            pdf.line({ { left, target }, { right, target } }, orange, 0.6f, true);
            pdf.text("Loudness as measured. Dashed: the target.", left, area.getBottom() + 10.0f, 7.0f, soft);
            y = area.getBottom() + 24.0f;
        }

        void table()
        {
            const auto& tracks = view.album.tracks;
            auto named = false;
            for (int i = 0; i < (int) tracks.size(); ++i)
                named = named || titleOf(i).isNotEmpty();
            struct Column { const char* name; float width; };
            std::vector<Column> columns { { "#", 18.0f }, { "Title", named ? 105.0f : 0.0f }, { "Start", 36.0f }, { "Length", 38.0f }, { "LUFS", 38.0f }, { "LRA", 30.0f }, { "Peak", 36.0f },
                                          { "Corr", 32.0f }, { "Gain dB", 44.0f }, { "Expected", 48.0f }, { "Result", 42.0f }, { "Res. peak", 48.0f } };
            auto total = 0.0f;
            for (const auto& c : columns)
                total += c.width;
            const auto stretch = (right - left) / total;
            const auto row = [&](const juce::StringArray& cells, int colour, bool bold)
            {
                auto x = left;
                for (size_t c = 0; c < columns.size(); ++c)
                {
                    const auto w = columns[c].width * stretch;
                    if (c <= 1)
                        pdf.text(Pdf::shorten(cells[(int) c], juce::jmax(0.0f, w - 5.0f), 8.0f, bold || c == 0), x, y - 4.0f, 8.0f, colour, bold || c == 0);
                    else
                        pdf.text(cells[(int) c], x + w, y - 4.0f, 8.0f, c == 8 && ! bold ? orange : colour, bold || c == 8, juce::Justification::right);
                    x += w;
                }
            };
            const auto header = [&]
            {
                juce::StringArray names;
                for (const auto& c : columns)
                    names.add(c.width > 0.0f ? c.name : "");
                y += 14.0f;
                row(names, soft, true);
                pdf.fill(left, y, right - left, 0.8f, ink);
            };
            need(44.0f);
            header();
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                if (y + 14.0f > bottom)
                {
                    newPage();
                    header();
                }
                const auto& p = tracks[i];
                const auto& r = view.results[i];
                y += 14.0f;
                row({ juce::String((int) i + 1), titleOf((int) i), formatTime(p.stats.start), formatTime(p.stats.end - p.stats.start), level(p.stats.lufs), juce::String(p.stats.range, 1),
                      level(p.stats.truePeakDb), juce::String(std::abs(p.stats.correlation) < 0.005f ? 0.0f : p.stats.correlation, 2), withSign(p.gainDb), level(p.expectedLufs), level(r.lufs), level(r.truePeakDb) }, ink, false);
                pdf.fill(left, y, right - left, 0.4f, hair);
            }
            y += 6.0f;
            paragraph("LUFS, LRA (loudness range) and Peak (dBTP) are of the sound as it came in. Expected is what the gain gives. Result was measured after it.", 7.0f, soft);
            if (const auto estimated = estimatedTracks(view.album); estimated.isNotEmpty())
                paragraph(estimated, 8.0f, orange, true);
            y += 12.0f;
        }

        //==============================================================================
        /** The places the first recommendation is about, as in the History view. */
        void history(juce::Rectangle<float> area, const Proposal& p)
        {
            const auto& t = p.stats;
            const auto length = juce::jmax(1.0, t.end - t.start);
            pdf.fill(area.getX(), area.getY(), area.getWidth(), area.getHeight(), shade);
            timeAxis(area, length);
            const auto topDb = 5.0f * std::ceil((juce::jmax(t.momentaryMax, view.album.usedTarget) + 1.0f) / 5.0f);
            const auto yOf = [&](float db) { return juce::jmap(juce::jlimit(topDb - 40.0f, topDb, db), topDb - 40.0f, topDb, area.getBottom(), area.getY()); };
            for (auto db = topDb - 10.0f; db > topDb - 40.0f; db -= 10.0f)
                pdf.text(juce::String(juce::roundToInt(db)), area.getX() - 3.0f, yOf(db) + 2.0f, 6.0f, soft, false, juce::Justification::right);
            loudness(area, t.start, t.start + length, topDb, 40.0f, blue);
            pdf.line({ { area.getX(), yOf(view.album.usedTarget) }, { area.getRight(), yOf(view.album.usedTarget) } }, orange, 0.6f, true);
            if (! p.limitedByPeak)
                return;
            const auto allowed = view.album.plan.ceilingDb + p.peakDb - juce::jmin(p.neededGainDb(), view.album.maxGainDb);
            for (const auto& m : p.peakBySecond)
                if (m.db > allowed + 0.05f)
                    pdf.fill(area.getX() + (float) ((m.time - t.start) / length) * area.getWidth() - 0.6f, area.getY(), 1.2f, 7.0f, alarm);
        }

        void spectrum(juce::Rectangle<float> area, const Proposal& p)
        {
            pdf.fill(area.getX(), area.getY(), area.getWidth(), area.getHeight(), shade);
            const auto xOf = [&](double hz) { return juce::jlimit(area.getX(), area.getRight(), area.getX() + (float) (std::log(hz / 20.0) / std::log(1000.0)) * area.getWidth()); };
            const auto yOf = [&](float db) { return juce::jmap(juce::jlimit(-60.0f, 6.0f, db), -60.0f, 6.0f, area.getBottom(), area.getY()); };
            for (const auto hz : { 50, 200, 1000, 5000 })
            {
                pdf.fill(xOf(hz), area.getY(), 0.4f, area.getHeight(), hair);
                pdf.text(hz < 1000 ? juce::String(hz) : juce::String(hz / 1000) + "k", xOf(hz), area.getBottom() + 8.0f, 6.0f, soft, false, juce::Justification::centred);
            }
            std::vector<juce::Point<float>> ofAlbum, ofTrack;
            for (int i = 0; i < numThirds; ++i)
            {
                ofAlbum.push_back({ xOf(thirdCentre(i)), yOf(view.album.spectrumDb[(size_t) i]) });
                ofTrack.push_back({ xOf(thirdCentre(i)), yOf(powerToDb(p.stats.spectrum[(size_t) i]) - p.stats.lufs) });
            }
            for (const auto& a : p.advice)
                if (a.hz > 0.0)
                    pdf.fill(xOf(a.hz) - 0.6f, area.getY(), 1.2f, area.getHeight(), a.priority == Priority::high ? alarm : 0xe3b36b);
            if (! view.album.single)   // it would lie under the other line
                pdf.line(ofAlbum, 0x8a94a8, 0.9f);
            pdf.line(ofTrack, blue, 1.1f);
        }

        void advice(const std::vector<Advice>& list)
        {
            auto kind = Kind::none;
            for (const auto& a : list)
            {
                if (a.kind != kind)
                {
                    need(42.0f);
                    y += 14.0f;
                    pdf.text(kindName(a.kind), left, y - 2.0f, 8.0f, soft, true);
                }
                kind = a.kind;
                need(26.0f);
                y += 3.0f;
                pdf.fill(left, y + 3.0f, 4.0f, 4.0f, a.priority == Priority::high ? alarm : a.priority == Priority::medium ? orange : paleBlue);
                paragraph((a.where.isNotEmpty() ? a.where + " into the track: " : juce::String()) + a.action, 9.0f, ink, true, 10.0f);
                paragraph(a.why, 8.0f, soft, false, 10.0f);
            }
        }

        void caption(const juce::String& s)
        {
            need(40.0f);
            y += 18.0f;
            pdf.text(s, left, y - 4.0f, 8.0f, blue, true);
        }

        void track(int i)
        {
            const auto& p = view.album.tracks[(size_t) i];
            need(200.0f);
            pdf.fill(left, y, right - left, 0.8f, ink);
            y += 20.0f;
            const auto name = juce::String(i + 1) + "  " + (titleOf(i).isNotEmpty() ? titleOf(i) : "Track " + juce::String(i + 1));
            const auto numbers = withSign(p.gainDb) + " dB";
            pdf.text(Pdf::shorten(name, right - left - 100.0f, 13.0f, true), left, y, 13.0f, ink, true);
            pdf.text(numbers, right, y, 13.0f, orange, true, juce::Justification::right);
            y += 13.0f;
            pdf.text((p.stats.exact ? juce::String() : formatTime(p.stats.start) + (settings.fromFiles ? " in the file, " : " on the timeline, ")) + formatTime(p.stats.end - p.stats.start) + " long. " + level(p.stats.lufs) + " LUFS becomes " + level(p.expectedLufs)
                         + ". Peak " + level(p.stats.truePeakDb) + " dBTP." + (p.measured ? " Levels measured from the recording." : ""), left, y, 8.0f, soft);
            y += 18.0f;
            pdf.text("Loudness (LUFS). Red: peaks that hold it back.", left + 14.0f, y, 7.0f, soft);
            pdf.text(view.album.single ? "Spectrum. Lines: see below." : "Spectrum. Grey: the album. Lines: see below.", left + 290.0f, y, 7.0f, soft);
            y += 4.0f;
            history({ left + 14.0f, y, 256.0f, 78.0f }, p);
            spectrum({ left + 290.0f, y, right - left - 290.0f, 78.0f }, p);
            y += 92.0f;
            if (const auto n = (size_t) i; n < view.notes.tracks.size() && ! view.notes.tracks[n].empty())
            {
                caption(juce::String("AI ENGINEER") + (view.notesAreOld ? " (about an earlier measurement)" : ""));
                advice(view.notes.tracks[n]);
            }
            caption("MEASURED");
            advice(p.advice);
            y += 16.0f;
        }

        juce::MemoryBlock make()
        {
            newPage();
            head();
            if (view.album.tracks.empty())
                paragraph("Nothing measured yet.", 10.0f, ink);
            else
            {
                overview();
                table();
            }
            if (! view.album.advice.empty())
            {
                caption(juce::String(wholeName(view.album)).toUpperCase() + ", MEASURED");
                advice(view.album.advice);
                y += 12.0f;
            }
            if (view.notes.album.isNotEmpty())
            {
                caption(juce::String(wholeName(view.album)).toUpperCase() + ", AI ENGINEER" + (view.notesAreOld ? " (about an earlier measurement)" : ""));
                paragraph(view.notes.album, 9.0f, ink);
                y += 16.0f;
            }
            for (int i = 0; i < (int) view.album.tracks.size(); ++i)
                track(i);
            for (int i = 0; i < pdf.getNumPages(); ++i)
            {
                pdf.selectPage(i);
                pdf.text("Loudnalyzer " + juce::String(JucePlugin_VersionString), left, Pdf::height - 26.0f, 7.0f, soft);
                pdf.text(juce::String(i + 1) + " / " + juce::String(pdf.getNumPages()), right, Pdf::height - 26.0f, 7.0f, soft, false, juce::Justification::right);
            }
            return pdf.finish(texts.album.isNotEmpty() ? texts.album : juce::String("Loudnalyzer report"));
        }
    };
}

juce::MemoryBlock makePdfReport(const AlbumView& view, const Settings& settings, const ReportTexts& texts) { return Report { view, settings, texts }.make(); }

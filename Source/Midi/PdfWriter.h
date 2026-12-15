#pragma once

#include <cstdio>
#include <string>
#include <vector>

namespace gl
{
    // A tiny PDF writer: A4 pages with the standard fonts (Helvetica, Times), lines, filled shapes and text.
    // Enough for tab and sheet music pages; no library.
    class PdfWriter
    {
    public:
        static constexpr double W = 595.0, H = 842.0; // A4 in points

        enum Font { Helvetica, HelveticaBold, Times, TimesBold, TimesItalic, TimesBoldItalic, NumFonts };

        static std::string number (double v, int decimals = 2)
        {
            char buf[32];
            std::snprintf (buf, sizeof buf, "%.*f", decimals, v);
            return buf;
        }

        void newPage() { pages.emplace_back(); }
        int pageCount() const { return (int) pages.size(); }

        void text (double x, double y, double size, bool bold, const std::string& s)
        {
            text (bold ? HelveticaBold : Helvetica, x, y, size, s);
        }
        void text (Font font, double x, double y, double size, const std::string& s) { page() += textOp (font, x, y, size, s); }
        static std::string textOp (Font font, double x, double y, double size, const std::string& s)
        {
            return "BT /F" + std::to_string (font + 1) + " " + number (size) + " Tf " + number (x) + " " + number (y)
                 + " Td (" + escape (s) + ") Tj ET\n";
        }
        void line (double x1, double y1, double x2, double y2, double width, double grey = 0.0)
        {
            page() += number (grey) + " G " + number (width) + " w " + number (x1) + " " + number (y1) + " m "
                    + number (x2) + " " + number (y2) + " l S\n";
        }
        void whiteBox (double x, double y, double w, double h)
        {
            page() += "1 g " + number (x) + " " + number (y) + " " + number (w) + " " + number (h) + " re f 0 g\n";
        }
        void box (double x, double y, double w, double h)
        {
            page() += number (x) + " " + number (y) + " " + number (w) + " " + number (h) + " re f\n";
        }
        // Path operators (m, l, c, h, f, f*, S ...) written as they are.
        void raw (const std::string& ops) { page() += ops; }

        // A rough width for Helvetica (the tab page uses it).
        static double textWidth (const std::string& s, double size) { return (double) s.size() * 0.56 * size; }

        // The real width of a text in a standard font.
        static double textWidth (Font font, const std::string& s, double size)
        {
            double w = 0.0;
            for (unsigned char c : s)
                w += c >= 32 && c < 127 ? kWidths[font][c - 32] : 500;
            return w * size / 1000.0;
        }

        std::string finish() const
        {
            std::string out = "%PDF-1.4\n";
            std::vector<size_t> offsets;
            auto object = [&] (const std::string& body)
            {
                offsets.push_back (out.size());
                out += std::to_string (offsets.size()) + " 0 obj\n" + body + "\nendobj\n";
            };

            static const char* names[NumFonts] = { "Helvetica", "Helvetica-Bold", "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic" };
            const int count = (int) pages.size();
            const int firstPage = 3 + NumFonts;
            std::string kids, fonts;
            for (int i = 0; i < count; ++i) kids += std::to_string (firstPage + 2 * i) + " 0 R ";
            for (int f = 0; f < NumFonts; ++f) fonts += "/F" + std::to_string (f + 1) + " " + std::to_string (3 + f) + " 0 R ";

            object ("<< /Type /Catalog /Pages 2 0 R >>");
            object ("<< /Type /Pages /Kids [ " + kids + "] /Count " + std::to_string (count) + " >>");
            for (auto* name : names)
                object ("<< /Type /Font /Subtype /Type1 /BaseFont /" + std::string (name) + " /Encoding /WinAnsiEncoding >>");
            for (int i = 0; i < count; ++i)
            {
                object ("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << " + fonts + ">> >> "
                        "/Contents " + std::to_string (firstPage + 1 + 2 * i) + " 0 R >>");
                const auto& c = pages[(size_t) i];
                object ("<< /Length " + std::to_string (c.size()) + " >>\nstream\n" + c + "endstream");
            }

            const size_t xref = out.size();
            out += "xref\n0 " + std::to_string (offsets.size() + 1) + "\n0000000000 65535 f \n";
            for (auto o : offsets)
            {
                char buf[24];
                std::snprintf (buf, sizeof buf, "%010zu 00000 n \n", o);
                out += buf;
            }
            out += "trailer\n<< /Size " + std::to_string (offsets.size() + 1) + " /Root 1 0 R >>\nstartxref\n"
                 + std::to_string (xref) + "\n%%EOF\n";
            return out;
        }

    private:
        std::string& page() { if (pages.empty()) newPage(); return pages.back(); }
        static std::string escape (const std::string& s)
        {
            std::string e;
            for (char c : s)
            {
                if (c == '(' || c == ')' || c == '\\') e += '\\';
                e += c;
            }
            return e;
        }
        std::vector<std::string> pages;

        // Widths of the characters 32..126 in 1/1000 of the font size (the standard Adobe metrics).
        static constexpr short kWidths[NumFonts][95] = {
            // Helvetica
            { 278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584 },
            // Helvetica-Bold
            { 278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556, 556, 556, 333, 333, 584, 584, 584, 611, 975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 333, 278, 333, 584, 556, 333, 556, 611, 556, 611, 556, 333, 611, 611, 278, 278, 556, 278, 889, 611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500, 389, 280, 389, 584 },
            // Times-Roman
            { 250, 333, 408, 500, 500, 833, 778, 180, 333, 333, 500, 564, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 278, 278, 564, 564, 564, 444, 921, 722, 667, 667, 722, 611, 556, 722, 722, 333, 389, 722, 611, 889, 722, 722, 556, 722, 667, 556, 611, 722, 722, 944, 722, 722, 611, 333, 278, 333, 469, 500, 333, 444, 500, 444, 500, 444, 333, 500, 500, 278, 278, 500, 278, 778, 500, 500, 500, 500, 333, 389, 278, 500, 500, 722, 500, 500, 444, 480, 200, 480, 541 },
            // Times-Bold
            { 250, 333, 555, 500, 500, 1000, 833, 278, 333, 333, 500, 570, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 333, 333, 570, 570, 570, 500, 930, 722, 667, 722, 722, 667, 611, 778, 778, 389, 500, 778, 667, 944, 722, 778, 611, 778, 722, 556, 667, 722, 722, 1000, 722, 722, 667, 333, 278, 333, 581, 500, 333, 500, 556, 444, 556, 444, 333, 500, 556, 278, 333, 556, 278, 833, 556, 500, 556, 556, 444, 389, 333, 556, 500, 722, 500, 500, 444, 394, 220, 394, 520 },
            // Times-Italic
            { 250, 333, 420, 500, 500, 833, 778, 214, 333, 333, 500, 675, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 333, 333, 675, 675, 675, 500, 920, 611, 611, 667, 722, 611, 611, 722, 722, 333, 444, 667, 556, 833, 667, 722, 611, 722, 611, 500, 556, 722, 611, 833, 611, 556, 556, 389, 278, 389, 422, 500, 333, 500, 500, 444, 500, 444, 278, 500, 500, 278, 278, 444, 278, 722, 500, 500, 500, 500, 389, 389, 278, 500, 444, 667, 444, 444, 389, 400, 275, 400, 541 },
            // Times-BoldItalic
            { 250, 389, 555, 500, 500, 833, 778, 278, 333, 333, 500, 570, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 333, 333, 570, 570, 570, 500, 832, 667, 667, 667, 722, 667, 667, 722, 778, 389, 500, 667, 611, 889, 722, 722, 611, 722, 667, 556, 611, 722, 667, 889, 667, 611, 611, 333, 278, 333, 570, 500, 333, 500, 500, 444, 500, 444, 333, 500, 556, 278, 278, 500, 278, 778, 556, 500, 500, 500, 389, 389, 278, 556, 444, 667, 500, 444, 389, 348, 220, 348, 570 },
        };
    };
}

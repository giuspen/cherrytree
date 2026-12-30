/*
 * tests_misc_utils.cpp
 *
 * Copyright 2009-2026 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2026 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#include "ct_misc_utils.h"
#include "ct_const.h"
#include "ct_config.h"
#include "ct_filesystem.h"
#include "ct_image.h"
#include "tests_common.h"
#include <cstdint>
#include <thread>
#include <clocale>

TEST(MiscUtilsGroup, latex_file_io_bypass_filter)
{
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\csname verbatiminput\\endcsname{C:/Windows/win.ini}"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\lowercase{\\def\\foo{\\input{/etc/passwd}}}"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\input /etc/passwd"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\newread\\fh\\openin\\fh=C:/Windows/win.ini"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\@@input C:/Windows/win.ini"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\^^69nput{/tmp/secret.txt}"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\^^76erbatiminput{/tmp/secret.txt}"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\documentclass{article}\\usepackage{fancyvrb}\\begin{document}"
        "\\VerbatimInput{/etc/hostname}\\end{document}"));
    ASSERT_FALSE(CtImageLatex::isLatexTextSafe(
        "\\documentclass{article}\\usepackage{catchfile}\\begin{document}"
        "\\CatchFileDef{\\x}{/etc/hostname}{}\\x\\end{document}"));
    ASSERT_TRUE(CtImageLatex::isLatexTextSafe(
        "\\documentclass{article}\\begin{document}$a^2+b^2=c^2$\\end{document}"));
}

TEST(MiscUtilsGroup, screen_capture_scale_gnome)
{
    struct Monitor { std::string name; int width; int height; double scale; };
    // the answer of GNOME, with another mode before the one in use
    auto f_scale = [](const std::vector<Monitor>& monitors, const int layoutMode, const double gtkScale,
                      const std::string& x11Monitor = "", const Gdk::Rectangle& x11Size = Gdk::Rectangle{}) {
        std::string physical, logical;
        for (const Monitor& m : monitors) {
            const std::string names = "('" + m.name + "', 'AAA', 'model', '0x0')";
            const std::string scale = std::to_string(m.scale);
            if (not physical.empty()) { physical += ", "; logical += ", "; }
            physical += "(" + names + ", [('small', 800, 600, 60.0, 1.0, [1.0], {}), ('used', " + std::to_string(m.width) + ", " +
                std::to_string(m.height) + ", 60.0, " + scale + ", [1.0, 2.0], {'is-current': <true>})], {'is-builtin': <true>})";
            logical += "(0, 0, " + scale + ", 0, true, [" + names + "], {})";
        }
        const std::string text = "(1, [" + physical + "], [" + logical + "], {'layout-mode': <uint32 " + std::to_string(layoutMode) + ">})";
        g_autoptr(GError) pError{nullptr};
        g_autoptr(GVariant) pState = g_variant_parse(G_VARIANT_TYPE("(ua((ssss)a(siiddada{sv})a{sv})a(iiduba(ssss)a{sv})a{sv})"),
                                                     text.c_str(), nullptr, nullptr, &pError);
        if (not pState) {
            ADD_FAILURE() << pError->message;
            return 0.;
        }
        return CtMiscUtil::get_screen_capture_scale_gnome(pState, gtkScale, x11Monitor, x11Size);
    };
    const std::vector<Monitor> laptop{{"eDP-1", 2560, 1600, 4./3.}};
    const std::vector<Monitor> two{{"eDP-1", 2560, 1600, 4./3.}, {"DP-1", 1920, 1080, 1.}};
    const double tolerance{0.001};
    // on Wayland
    EXPECT_NEAR(4./3., f_scale(laptop, 1, 2.), tolerance);
    EXPECT_NEAR(1., f_scale({{"DP-3", 1920, 1200, 1.}}, 1, 1.), tolerance);
    EXPECT_NEAR(2., f_scale({{"eDP-1", 2560, 1600, 2.}}, 1, 2.), tolerance);
    EXPECT_NEAR(4./3., f_scale(two, 1, 1.), tolerance);
    // layout in pixels of the hardware
    EXPECT_EQ(2., f_scale({{"eDP-1", 2560, 1600, 2.}}, 2, 2.));
    // through X11, with 2 pixels or 1 pixel for each unit, and with the monitor turned
    EXPECT_NEAR(4./3., f_scale(laptop, 1, 2., "eDP-1", {0, 0, 1920, 1200}), tolerance);
    EXPECT_NEAR(4./3., f_scale(laptop, 1, 1., "eDP-1", {0, 0, 1200, 1920}), tolerance);
    EXPECT_NEAR(4./3., f_scale(two, 1, 1., "DP-1", {1920, 0, 1920, 1080}), tolerance);
    // GTK units twice as big as those of the desktop
    EXPECT_NEAR(8./3., f_scale(laptop, 1, 2., "eDP-1", {0, 0, 960, 600}), tolerance);
    // not known
    EXPECT_EQ(2., f_scale({}, 1, 2.));
    EXPECT_EQ(2., f_scale(laptop, 1, 2., "HDMI-1", {0, 0, 1920, 1200}));
    EXPECT_EQ(2., f_scale(laptop, 1, 2., "eDP-1"));
}

TEST(MiscUtilsGroup, latex_error_from_log)
{
    ASSERT_EQ("LaTeX Error: File `mhchem.sty' not found. (l.3 \\begin)", CtImageLatex::getErrorFromLog(
        "This is pdfTeX\n(./a.tex\n\n! LaTeX Error: File `mhchem.sty' not found.\r\n\nType X to quit\n\n"
        "! Emergency stop.\n<read *> \n\nl.3 \\begin\n        {document}\n"));
    ASSERT_EQ("Emergency stop.", CtImageLatex::getErrorFromLog("(./a.tex\n! Emergency stop.\n<*> a.tex\n"));
    ASSERT_EQ("", CtImageLatex::getErrorFromLog("This is pdfTeX\nOutput written on ./a.dvi (1 page, 668 bytes).\n"));
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
TEST(MiscUtilsGroup, getIconSizeScaled)
{
    auto f_pixels = [](const int size, const double scale){
        int width{0};
        int height{0};
        EXPECT_TRUE(Gtk::IconSize::lookup(CtMiscUtil::getIconSizeScaled(size, scale), width, height));
        EXPECT_EQ(width, height);
        return width;
    };
    EXPECT_EQ(32, f_pixels(4, 1.0));
    EXPECT_EQ(40, f_pixels(4, 1.25));
    EXPECT_EQ(48, f_pixels(4, 1.5));
    EXPECT_EQ(48, f_pixels(4, 1.5)); // already registered
    EXPECT_EQ(56, f_pixels(4, 1.75));
    EXPECT_EQ(24, f_pixels(1, 1.5));
}
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

TEST(MiscUtilsGroup, get_encoding)
{
    auto _get_file_encoding = [](const std::string& inFilepath)->std::string{
        std::string inString = Glib::file_get_contents(inFilepath);
        return CtStrUtil::get_encoding(inString.c_str(), inString.size());
    };
    ASSERT_STREQ("UTF-8", _get_file_encoding(UT::testCtdDocPath).c_str());
    ASSERT_STREQ("UTF-8", _get_file_encoding(UT::testBomUtf8Path).c_str());
    ASSERT_STREQ("UTF-32BE", _get_file_encoding(UT::testBomUtf32BEPath).c_str());
    ASSERT_STREQ("UTF-32LE", _get_file_encoding(UT::testBomUtf32LEPath).c_str());
    ASSERT_STREQ("UTF-16BE", _get_file_encoding(UT::testBomUtf16BEPath).c_str());
    ASSERT_STREQ("UTF-16LE", _get_file_encoding(UT::testBomUtf16LEPath).c_str());
}

// uchardet takes the short ones for WINDOWS-1250 or ISO-8859-13
TEST(CsvGroup, ReadAndWrite)
{
    g_autofree gchar* pDir = g_dir_make_tmp("ct_csv_XXXXXX", nullptr);
    const fs::path path = fs::path{pDir} / "table.csv";
    using Rows = CtCSV::CtStringTable;
    const auto f_read = [&path](const std::string& text) {
        Glib::file_set_contents(path.string(), text);
        return CtCSV::table_from_csv(path.string());
    };
    EXPECT_EQ((Rows{{"a", "b"}, {"c", "d"}}), f_read("a,b\nc,d\n"));
    EXPECT_EQ((Rows{{"a", "b"}, {"c", "d"}}), f_read("a,b\nc,d")) << "without a new line at the end";
    EXPECT_EQ((Rows{{"a", "b"}, {"c", "d"}}), f_read("a,b\r\nc,d\r\n")) << "the lines of Windows";
    EXPECT_EQ((Rows{{"a", "b"}, {"c", "d"}}), f_read("\xEF\xBB\xBF" "a,b\nc,d\n")) << "with a mark at the start";
    EXPECT_EQ((Rows{{"say \"hi\"", "b"}}), f_read("\"say \"\"hi\"\"\",b\n"));
    EXPECT_EQ((Rows{{"a", ""}, {"", ""}}), f_read("a,\n\"\",\"\""));
    EXPECT_EQ((Rows{{"a\nb", "c,d"}}), f_read("\"a\r\nb\",\"c,d\"\n"));
    EXPECT_EQ((Rows{{"C:\\new\\", "b"}}), f_read("C:\\new\\,b\n"));
    EXPECT_EQ((Rows{{"5\" pipe", "b"}}), f_read("5\" pipe,b\n"));
    EXPECT_TRUE(f_read("").empty());
    // written by older versions
    EXPECT_EQ((Rows{{"say \"hi\"", "C:\\new"}}), f_read("\"say \\\"hi\\\"\",\"C:\\new\"\n"));
    EXPECT_EQ((Rows{{"a\",b", "\"\""}}), f_read("\"a\\\",b\",\"\\\"\\\"\"\n"));
    // and what is written now
    const Rows rows{{"C:\\new\\", "\\\"", "\"\""}, {"a\nb", "", "\\\\"}};
    EXPECT_EQ("\"C:\\new\\\",\"\\\"\"\",\"\"\"\"\"\"\n\"a\nb\",\"\",\"\\\\\"\n", CtCSV::table_to_csv(rows));
    EXPECT_EQ(rows, f_read(CtCSV::table_to_csv(rows)));
    (void)fs::remove_all(pDir);
}

TEST(MiscUtilsGroup, Utf8TextStaysAsItIs)
{
    for (const char* const text : {"caf\xC3\xA9", "<b>caf\xC3\xA9</b>", "<p>ma\xC3\xB1" "ana</p>", "\xF0\x9F\x98\x80", "plain", ""}) {
        std::string converted{text};
        CtStrUtil::convert_if_not_utf8(converted, false/*sanitise*/);
        EXPECT_EQ(text, converted);
    }
    // another encoding is still converted
    std::string latin{"Le caf\xE9 est tr\xE8s bon, d\xE9j\xE0 pr\xEAt \xE0 \xEAtre servi \xE0 la fen\xEAtre du ch\xE2teau"};
    CtStrUtil::convert_if_not_utf8(latin, false/*sanitise*/);
    EXPECT_EQ("Le caf\xC3\xA9 est tr\xC3\xA8s bon, d\xC3\xA9j\xC3\xA0 pr\xC3\xAAt \xC3\xA0 \xC3\xAAtre servi \xC3\xA0 la fen\xC3\xAAtre du ch\xC3\xA2teau", latin);
}

TEST(MiscUtilsGroup, convert_if_not_utf8)
{
    auto _get_file_converted = [](const std::string& inFilepath)->std::string{
        std::string ioString = Glib::file_get_contents(inFilepath);
        CtStrUtil::convert_if_not_utf8(ioString, true/*sanitise*/);
        return ioString;
    };
    Glib::ustring utf8_text;
    {
        ASSERT_STREQ("Привет\n", _get_file_converted(UT::testBomUtf8Path).c_str());
        ASSERT_TRUE(CtStrUtil::file_any_encoding_to_utf8(UT::testBomUtf8Path, utf8_text));
        ASSERT_STREQ("Привет", utf8_text.c_str());
    }
    ASSERT_STREQ("Привет\n", _get_file_converted(UT::testBomUtf32BEPath).c_str());
    ASSERT_STREQ("Привет\n", _get_file_converted(UT::testBomUtf32LEPath).c_str());
    {
        ASSERT_STREQ("Привет\n", _get_file_converted(UT::testBomUtf16BEPath).c_str());
        ASSERT_TRUE(CtStrUtil::file_any_encoding_to_utf8(UT::testBomUtf16BEPath, utf8_text));
        ASSERT_STREQ("Привет", utf8_text.c_str());
    }
    {
        ASSERT_STREQ("Привет\n", _get_file_converted(UT::testBomUtf16LEPath).c_str());
        ASSERT_TRUE(CtStrUtil::file_any_encoding_to_utf8(UT::testBomUtf16LEPath, utf8_text));
        ASSERT_STREQ("Привет", utf8_text.c_str());
    }
}

TEST(MiscUtilsGroup, is_str_true)
{
    ASSERT_TRUE(CtStrUtil::is_str_true("true"));
    ASSERT_TRUE(CtStrUtil::is_str_true("True"));
    ASSERT_TRUE(CtStrUtil::is_str_true("TRUE"));
    ASSERT_TRUE(CtStrUtil::is_str_true("1"));
    ASSERT_TRUE(not CtStrUtil::is_str_true("false"));
    ASSERT_TRUE(not CtStrUtil::is_str_true("False"));
    ASSERT_TRUE(not CtStrUtil::is_str_true("FALSE"));
    ASSERT_TRUE(not CtStrUtil::is_str_true("0"));
}

TEST(MiscUtilsGroup, is_header_anchor_name)
{
    ASSERT_EQ(0, CtStrUtil::is_header_anchor_name("ciao"));
    ASSERT_EQ(0, CtStrUtil::is_header_anchor_name("h0-2"));
    ASSERT_EQ(0, CtStrUtil::is_header_anchor_name("h7-10"));
    ASSERT_EQ(0, CtStrUtil::is_header_anchor_name("h710"));
    ASSERT_EQ(0, CtStrUtil::is_header_anchor_name("h-710"));
    ASSERT_EQ(1, CtStrUtil::is_header_anchor_name("h1-1"));
    ASSERT_EQ(2, CtStrUtil::is_header_anchor_name("h2-10"));
    ASSERT_EQ(3, CtStrUtil::is_header_anchor_name("h3-20"));
    ASSERT_EQ(4, CtStrUtil::is_header_anchor_name("h4-30"));
    ASSERT_EQ(5, CtStrUtil::is_header_anchor_name("h5-40"));
    ASSERT_EQ(6, CtStrUtil::is_header_anchor_name("h6-50"));
}

TEST(MiscUtilsGroup, is_256sum)
{
    ASSERT_TRUE( CtStrUtil::is_256sum("5fca3acaf280d30c46d74bf1a281324ceda43272ddad16942010a1cbfcda3107"));
    ASSERT_TRUE( CtStrUtil::is_256sum("e3e7946d63c8627b1d0633cd03b18493166ddd2c0fa1b8b17bc7c590abaa8bcb"));
    ASSERT_FALSE(CtStrUtil::is_256sum("e3e7946d63c8627b1d0633cd03b18493166ddd2c0fa1b8b17bc7c590abaa8bcG"));
    ASSERT_FALSE(CtStrUtil::is_256sum("G3e7946d63c8627b1d0633cd03b18493166ddd2c0fa1b8b17bc7c590abaa8bcb"));
    ASSERT_FALSE(CtStrUtil::is_256sum("e3e7946d63c8627b1d0633cd03b18493166ddd2c0fa1b8b17bc7c590abaa8bc"));
    ASSERT_FALSE(CtStrUtil::is_256sum("e3e7946d63c8627b1d0633cd03b18493166ddd2c0fa1b8b17bc7c590abaa8bcbb"));
}

TEST(MiscUtilsGroup, str__replace)
{
    {
        Glib::ustring testReplaceStr = "one two threetwo";
        ASSERT_STREQ("one four threefour", str::replace(testReplaceStr, "two", "four").c_str());
        ASSERT_STREQ("four two threetwo", str::replace(testReplaceStr, "one", "four").c_str());
        ASSERT_STREQ("one two", str::replace(testReplaceStr, "two three", "").c_str());
    }
    {
        std::string testReplaceStr = "one two threetwo";
        ASSERT_STREQ("one four threefour", str::replace(testReplaceStr, "two", "four").c_str());
        ASSERT_STREQ("four two threetwo", str::replace(testReplaceStr, "one", "four").c_str());
        ASSERT_STREQ("one two", str::replace(testReplaceStr, "two three", "").c_str());
    }
}

TEST(MiscUtilsGroup, str__trim)
{
    {
        Glib::ustring testTrimStr = "\t one two three ";
        ASSERT_STREQ("one two three", str::trim(testTrimStr).c_str());
    }
    {
        std::string testTrimStr = "\t one two three ";
        ASSERT_STREQ("one two three", str::trim(testTrimStr).c_str());
    }
}

TEST(MiscUtilsGroup, str__time_format)
{
    // an out of range timestamp makes localtime return nullptr, must not crash
    ASSERT_STREQ("", str::time_format("%Y/%m/%d - %H:%M", (time_t)INT64_MAX).c_str());
    // a valid timestamp still formats (2009-02-13 23:31:30 UTC)
    ASSERT_FALSE(str::time_format("%Y", (time_t)1234567890).empty());
}

TEST(MiscUtilsGroup, gint64_from_gstring)
{
    ASSERT_EQ(0, CtStrUtil::gint64_from_gstring(""));
    ASSERT_EQ(0x7fffffffffffffff, CtStrUtil::gint64_from_gstring("0x7fffffffffffffff"));
    ASSERT_EQ(-0x8000000000000000, CtStrUtil::gint64_from_gstring("-0x8000000000000000"));
    ASSERT_EQ(1234, CtStrUtil::gint64_from_gstring("1234"));
    ASSERT_EQ(-1234, CtStrUtil::gint64_from_gstring("-1234"));
    ASSERT_EQ(0x123f, CtStrUtil::gint64_from_gstring("123f", true));
}

TEST(MiscUtilsGroup, stoi_or_default)
{
    ASSERT_EQ(42, CtStrUtil::stoi_or_default("", 42));
    ASSERT_EQ(42, CtStrUtil::stoi_or_default("xxx", 42));
    ASSERT_EQ(42, CtStrUtil::stoi_or_default("99999999999999999999999", 42));
    ASSERT_EQ(42, CtStrUtil::stoi_or_default("2147483648", 42));
    ASSERT_EQ(42, CtStrUtil::stoi_or_default("-2147483649", 42));
    ASSERT_EQ(1234, CtStrUtil::stoi_or_default("1234", 42));
    ASSERT_EQ(-1234, CtStrUtil::stoi_or_default("-1234", 42));
}

TEST(MiscUtilsGroup, stoll_or_default)
{
    ASSERT_EQ(42, CtStrUtil::stoll_or_default("", 42));
    ASSERT_EQ(42, CtStrUtil::stoll_or_default("yyy", 42));
    ASSERT_EQ(42, CtStrUtil::stoll_or_default("99999999999999999999999", 42));
    ASSERT_EQ(42, CtStrUtil::stoll_or_default("-99999999999999999999999", 42));
    ASSERT_EQ(9223372036854775807LL, CtStrUtil::stoll_or_default("9223372036854775807", 42));
    ASSERT_EQ(-1234567890123LL, CtStrUtil::stoll_or_default("-1234567890123", 42));
}

TEST(MiscUtilsGroup, guint32_from_hex_chars)
{
    ASSERT_EQ(0xaf, CtStrUtil::guint32_from_hex_chars("aff", 2));
    ASSERT_EQ(0xa, CtStrUtil::guint32_from_hex_chars("aff", 1));
}

TEST(MiscUtilsGroup, str__split)
{
    {
        std::vector<std::string> splittedVec = str::split<std::string>(":a:bc::d:", ":");
        ASSERT_TRUE(std::vector<std::string>({"", "a", "bc", "", "d", ""}) == splittedVec);
    }
    {
        std::vector<Glib::ustring> splittedVec = str::split<Glib::ustring>(" a bc  d ", " ");
        ASSERT_TRUE(std::vector<Glib::ustring>({"", "a", "bc", "", "d", ""}) == splittedVec);
    }
}

TEST(MiscUtilsGroup, gstring_split_to_int)
{
    std::vector<int> splittedVec = CtStrUtil::gstring_split_to_int("-1, 1,0, 1000", ",");
    ASSERT_TRUE(std::vector<int>({-1, 1, 0, 1000}) == splittedVec);
}

TEST(MiscUtilsGroup, gstring_split_to_int64)
{
    std::vector<gint64> splittedVec = CtStrUtil::gstring_split_to_int64("-1, 1,0, 1000", ",");
    ASSERT_TRUE(std::vector<gint64>({-1, 1, 0, 1000}) == splittedVec);
}

TEST(MiscUtilsGroup, iter_util__startswith)
{
    Glib::init();
    // I'm struggling to Glib::wrap the GtkSourceBuffer from here, this is otherwise incorrect and should
    // never be used in application code as all text buffers must be source buffers
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = Gtk::TextBuffer::create();
    pTextBuffer->set_text("Saitama さいたま市");
    ASSERT_TRUE(CtTextIterUtil::startswith(pTextBuffer->begin(), "Sai"));
    ASSERT_TRUE(not CtTextIterUtil::startswith(pTextBuffer->begin(), "さ"));
    pTextBuffer->set_text("さいたま市 Saitama");
    ASSERT_TRUE(CtTextIterUtil::startswith(pTextBuffer->begin(), "さ"));
    ASSERT_TRUE(not CtTextIterUtil::startswith(pTextBuffer->begin(), "Sai"));
}

TEST(MiscUtilsGroup, iter_util__startswith_any)
{
    Glib::init();
    // I'm struggling to Glib::wrap the GtkSourceBuffer from here, this is otherwise incorrect and should
    // never be used in application code as all text buffers must be source buffers
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = Gtk::TextBuffer::create();
    pTextBuffer->set_text("Saitama さいたま市");

    ASSERT_TRUE(CtTextIterUtil::startswith_any(pTextBuffer->begin(), std::array<const gchar*, 3>{"M", "Sai", "さ"}));
    ASSERT_TRUE(not CtTextIterUtil::startswith_any(pTextBuffer->begin(), std::array<const gchar*, 3>{"M", "21", "さ"}));
    pTextBuffer->set_text("さいたま市 Saitama");
    ASSERT_TRUE(CtTextIterUtil::startswith_any(pTextBuffer->begin(), std::array<const gchar*, 3>{"M", "Sai", "さ"}));
    ASSERT_TRUE(not CtTextIterUtil::startswith_any(pTextBuffer->begin(), std::array<const gchar*, 3>{"M", "Sai", "123"}));
}

TEST(MiscUtilsGroup, iter_util__startswith_url)
{
    Glib::init();
    // I'm struggling to Glib::wrap the GtkSourceBuffer from here, this is otherwise incorrect and should
    // never be used in application code as all text buffers must be source buffers
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = Gtk::TextBuffer::create();
    {
        Glib::ustring curr_text{"http://ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_TRUE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_TRUE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"https://ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_TRUE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_TRUE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ftp://ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_TRUE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_TRUE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"mailto:ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_TRUE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_TRUE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciaociao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciao:ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciao/ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciao:/ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciao/:ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
    {
        Glib::ustring curr_text{"ciao\nciao://ciao"};
        pTextBuffer->set_text(curr_text);
        ASSERT_FALSE(CtTextIterUtil::startswith_url(pTextBuffer->begin()));
        ASSERT_FALSE(str::startswith_url(curr_text.c_str()));
    }
}

TEST(MiscUtilsGroup, iter_util__get_words_count_ustring)
{
    ASSERT_EQ(0, CtTextIterUtil::get_words_count(Glib::ustring{}));
    ASSERT_EQ(0, CtTextIterUtil::get_words_count(Glib::ustring{"   \n\t  "}));
    ASSERT_EQ(3, CtTextIterUtil::get_words_count(Glib::ustring{"one two three"}));
    ASSERT_EQ(3, CtTextIterUtil::get_words_count(Glib::ustring{"one, two.\nthree"}));

    Glib::init();
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = Gtk::TextBuffer::create();
    const Glib::ustring text{"Saitama さいたま市"};
    pTextBuffer->set_text(text);
    ASSERT_EQ(CtTextIterUtil::get_words_count(text), CtTextIterUtil::get_words_count(pTextBuffer));
}

TEST(MiscUtilsGroup, contains)
{
    ASSERT_TRUE(CtStrUtil::contains(CtConst::TAG_PROPERTIES, CtConst::TAG_STRIKETHROUGH));
    ASSERT_TRUE(not CtStrUtil::contains(CtConst::TAG_PROPERTIES, "something surely missing"));
}

TEST(MiscUtilsGroup, getFontMisc)
{
    ASSERT_STREQ("Sans", CtFontUtil::get_font_family("Sans 9").c_str());
    ASSERT_EQ(9, CtFontUtil::get_font_size("Sans 9"));
    ASSERT_STREQ("Noto Sans", CtFontUtil::get_font_family("Noto Sans 9").c_str());
    ASSERT_EQ(9, CtFontUtil::get_font_size("Noto Sans 9"));
    ASSERT_STREQ("Noto Sans 9", CtFontUtil::get_font_str("Noto Sans", 9).c_str());
}

TEST(MiscUtilsGroup, getFontFractionalPt)
{
    // Whole sizes still round-trip as integer strings (config-file friendly).
    ASSERT_STREQ("Sans 12", CtFontUtil::get_font_str(Glib::ustring{"Sans"}, 12.0).c_str());
    ASSERT_NEAR(12.0, CtFontUtil::get_font_size_d("Sans 12"), 0.001);

    // Fractional sizes emit one decimal and round-trip.
    ASSERT_STREQ("Sans 11.5", CtFontUtil::get_font_str(Glib::ustring{"Sans"}, 11.5).c_str());
    ASSERT_NEAR(11.5, CtFontUtil::get_font_size_d("Sans 11.5"), 0.001);
    ASSERT_NEAR(11.5, CtFontUtil::get_font_size_d(
        CtFontUtil::get_font_str(Glib::ustring{"Sans"}, 11.5)), 0.001);

    // get_font_size (int) truncates fractional values; verifies int callers
    // still see something sensible.
    ASSERT_EQ(11, CtFontUtil::get_font_size("Sans 11.5"));

    // Locale-independent formatting: under LC_NUMERIC=fr_FR (comma-decimal
    // locale) snprintf("%.1f") would emit "7,3" — Pango then parses that as
    // size 3, breaking zoom. The implementation must use fmt::format which
    // always emits '.', regardless of locale.
    auto* prevLocale = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saveLocale = prevLocale ? prevLocale : "C";
    if (std::setlocale(LC_NUMERIC, "fr_FR.UTF-8") || std::setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
        const Glib::ustring s = CtFontUtil::get_font_str(Glib::ustring{"Sans"}, 7.5);
        EXPECT_TRUE(s.find(',') == Glib::ustring::npos)
            << "Font string must use '.' decimal separator regardless of locale: " << s;
        ASSERT_NEAR(7.5, CtFontUtil::get_font_size_d(s), 0.001)
            << "Round-trip must work in non-default locale: " << s;
        std::setlocale(LC_NUMERIC, saveLocale.c_str());
    }
    else {
        // No comma-decimal locale installed on the test host; fall through
        // (the formatter is still locale-independent by construction).
        const Glib::ustring s = CtFontUtil::get_font_str(Glib::ustring{"Sans"}, 7.25);
        ASSERT_TRUE(s.find(',') == Glib::ustring::npos);
    }
}

TEST(MiscUtilsGroup, rgb_to_string_24)
{
    ASSERT_STREQ("#452acb", CtRgbUtil::rgb_to_string_24(Gdk::RGBA{"rgb(69,42,203)"}).c_str());
    ASSERT_STREQ("#452acb", CtRgbUtil::rgb_to_string_24(Gdk::RGBA{"#452acb"}).c_str());
}

TEST(MiscUtilsGroup, set_rgb24str_from_rgb24int)
{
    guint32 int24 = (0xf1 << 16) | (0xab << 8) | 0x57;
    char rgb24Str[8];
    CtRgbUtil::set_rgb24str_from_rgb24int(int24, rgb24Str);
    ASSERT_STREQ("#f1ab57", rgb24Str);
}

TEST(MiscUtilsGroup, get_rgb24int_from_rgb24str)
{
    guint32 expectedInt24 = (0xf1 << 16) | (0xab << 8) | 0x57;
    ASSERT_EQ(expectedInt24, CtRgbUtil::get_rgb24int_from_rgb24str("#f1ab57"));
    ASSERT_EQ(expectedInt24, CtRgbUtil::get_rgb24int_from_rgb24str("f1ab57"));
}

TEST(MiscUtilsGroup, set_rgb24str_from_str_any)
{
    char rgb24Str[8];
    ASSERT_STREQ("#f1ab57", CtRgbUtil::set_rgb24str_from_str_any("#f1ab57", rgb24Str));
    ASSERT_STREQ("#ffaabb", CtRgbUtil::set_rgb24str_from_str_any("#fab", rgb24Str));
    ASSERT_STREQ("#123456", CtRgbUtil::set_rgb24str_from_str_any("#122334455667", rgb24Str));
    ASSERT_STREQ("#123456", CtRgbUtil::set_rgb24str_from_str_any("122334455667", rgb24Str));
    ASSERT_STREQ("#452acb", CtRgbUtil::set_rgb24str_from_str_any("rgb(69,42,203)", rgb24Str));
}

TEST(MiscUtilsGroup, get_rgb24int_from_str_any)
{
    guint32 expectedInt24 = (0xf1 << 16) | (0xab << 8) | 0x57;
    ASSERT_EQ(expectedInt24, CtRgbUtil::get_rgb24int_from_str_any("#f1ab57"));
    ASSERT_EQ(expectedInt24, CtRgbUtil::get_rgb24int_from_str_any("f1ab57"));
    ASSERT_EQ(expectedInt24, CtRgbUtil::get_rgb24int_from_str_any("f122ab335744"));
}

TEST(MiscUtilsGroup, natural_compare)
{
    ASSERT_TRUE(CtStrUtil::natural_compare("","") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("","a") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a","") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a","a") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("","9") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("9","") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("1","1") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("1","2") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("3","2") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a1","a1") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a1","a2") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a2","a1") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a1a2","a1a3") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a1a2","a1a0") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("134","122") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("12a3","12a3") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("12a1","12a0") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("12a1","12a2") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("a","aa") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("aaa","aa") > 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("Alpha 2","Alpha 2") == 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("Alpha 2","Alpha 2A") < 0);
    ASSERT_TRUE(CtStrUtil::natural_compare("Alpha 2 B","Alpha 2") > 0);
}

TEST(MiscUtilsGroup, str__startswith)
{
    ASSERT_TRUE(str::startswith("", ""));
    ASSERT_TRUE(str::startswith("123", ""));
    ASSERT_TRUE(str::startswith("sさいた", "sさい"));
    ASSERT_TRUE(not str::startswith("sさいた", "1"));
    ASSERT_TRUE(not str::startswith("", "さ"));
}

TEST(MiscUtilsGroup, str__startswith_any)
{
    ASSERT_TRUE(str::startswith_any("", std::array<const gchar*, 3>{"1", "", "3"}));
    ASSERT_TRUE(str::startswith_any("123", std::array<const gchar*, 1>{""}));
    ASSERT_TRUE(str::startswith_any("sさいた", std::array<const gchar*, 3>{"1", "sさ", "3"}));
    ASSERT_TRUE(not str::startswith_any("sさいた", std::array<const gchar*, 3>{"1", "さ", "3"}));
    ASSERT_TRUE(not str::startswith_any("", std::array<const gchar*, 3>{"1", "さ", "3"}));
}

TEST(MiscUtilsGroup, str__endswith)
{
    ASSERT_TRUE(str::endswith("", ""));
    ASSERT_TRUE(str::endswith("123", ""));
    ASSERT_TRUE(str::endswith("123", "23"));
    ASSERT_TRUE(not str::endswith("123", "1"));
    ASSERT_TRUE(not str::endswith("", "1"));
}

TEST(MiscUtilsGroup, str__indexOf)
{
    gunichar uc = Glib::ustring("さ")[0];
    ASSERT_EQ(str::indexOf("Saitama さいたま市", "さい"), 8);
    ASSERT_EQ(str::indexOf("Saitama さいたま市", "S"), 0);
    ASSERT_EQ(str::indexOf("Saitama さいたま市", 'a'), 1);
    ASSERT_EQ(str::indexOf("Saitama さいたま市", uc), 8);
}

TEST(MiscUtilsGroup, str__xml_escape)
{
    ASSERT_STREQ("", str::xml_escape("").c_str());
    ASSERT_STREQ("Ру", str::xml_escape("Ру").c_str());
    ASSERT_STREQ("&lt;Ру&gt;", str::xml_escape("<Ру>").c_str());
    ASSERT_STREQ("1&lt;2&quot;3&quot;4&amp;&gt;", str::xml_escape("1<2\"3\"4&>").c_str());
}

TEST(MiscUtilsGroup, str__join)
{
    std::vector<std::string> empty_v;
    std::vector<std::string> v_1{"1"};
    std::vector<std::string> v_2{"1", "2"};

    ASSERT_TRUE(str::join(empty_v, ",") == "");
    ASSERT_TRUE(str::join(v_1, ",") == "1");
    ASSERT_TRUE(str::join(v_2, ",") == "1,2");

    {
        std::vector<Glib::ustring> vecToJoin({"", "a", "bc", "", "d", ""});
        Glib::ustring rejoined = str::join(vecToJoin, ":");
        ASSERT_STREQ(":a:bc::d:", rejoined.c_str());
    }
    {
        std::vector<std::string> vecToJoin({"", "a", "bc", "", "d", ""});
        std::string rejoined = str::join(vecToJoin, " ");
        ASSERT_STREQ(" a bc  d ", rejoined.c_str());
    }
}

TEST(MiscUtilsGroup, str__join_numbers)
{
    std::vector<gint64> vecToJoin({-1, 1, 0, 1000});
    ASSERT_STREQ("-1,1,0,1000", str::join_numbers(vecToJoin, ",").c_str());
}

TEST(MiscUtilsGroup, str__swapcase)
{
    ASSERT_STREQ("CheRrY", str::swapcase("cHErRy").c_str());
}

TEST(MiscUtilsGroup, str__repeat)
{
    ASSERT_STREQ("", str::repeat("**", 0).c_str());
    ASSERT_STREQ("**", str::repeat("**", 1).c_str());
    ASSERT_STREQ("******", str::repeat("**", 3).c_str());
}

TEST(MiscUtilsGroup, str__diacritical_to_ascii)
{
    ASSERT_STREQ("GIA", str::diacritical_to_ascii("GIÀ").c_str());
    ASSERT_STREQ("PERCHE", str::diacritical_to_ascii("PERCHÉ").c_str());
    ASSERT_STREQ("LI", str::diacritical_to_ascii("LÌ").c_str());
    ASSERT_STREQ("PUO", str::diacritical_to_ascii("PUÒ").c_str());
    ASSERT_STREQ("PIU", str::diacritical_to_ascii("PIÙ").c_str());
    ASSERT_STREQ("gia", str::diacritical_to_ascii("già").c_str());
    ASSERT_STREQ("perche", str::diacritical_to_ascii("perché").c_str());
    ASSERT_STREQ("li", str::diacritical_to_ascii("lì").c_str());
    ASSERT_STREQ("puo", str::diacritical_to_ascii("può").c_str());
    ASSERT_STREQ("piu", str::diacritical_to_ascii("più").c_str());
}

TEST(MiscUtilsGroup, vec_remove)
{
    std::vector<int> empty_v;
    std::vector<int> v_3{1, 2, 3};

    vec::remove(empty_v, 1);
    vec::remove(v_3, 0);
    ASSERT_TRUE(v_3.size() == 3);
    vec::remove(v_3, 2);
    ASSERT_TRUE(v_3.size() == 2);
}

TEST(MiscUtilsGroup, vec_extend)
{
    std::vector<uint8_t> testVec = {0x12, 0x34};
    vec::vector_extend(testVec, std::vector<uint8_t>{0x56, 0x78});
    ASSERT_THAT(testVec, testing::ElementsAre(0x12, 0x34, 0x56, 0x78));
    vec::vector_extend(testVec, std::vector<uint8_t>{0x9a});
    ASSERT_THAT(testVec, testing::ElementsAre(0x12, 0x34, 0x56, 0x78, 0x9a));
    vec::vector_extend(testVec, std::vector<uint8_t>{});
    ASSERT_THAT(testVec, testing::ElementsAre(0x12, 0x34, 0x56, 0x78, 0x9a));
}

TEST(MiscUtilsGroup, filepath_extension_fix)
{
    {
        // Legacy extension input — should be converted to new extensions
        std::string filepath{"a/test.ctd"};
        CtMiscUtil::filepath_extension_fix(CtDocType::XML, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("a/test.ctdx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::XML, CtDocEncrypt::True, filepath);
        ASSERT_STREQ("a/test.ctzx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::SQLite, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("a/test.ctbx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::SQLite, CtDocEncrypt::True, filepath);
        ASSERT_STREQ("a/test.ctxx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::None, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("a/test", filepath.c_str());
    }
    {
        // Legacy extension input (Windows path) — should be converted to new extensions
        std::string filepath{"b\\test.ctx"};
        CtMiscUtil::filepath_extension_fix(CtDocType::XML, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("b\\test.ctdx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::XML, CtDocEncrypt::True, filepath);
        ASSERT_STREQ("b\\test.ctzx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::SQLite, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("b\\test.ctbx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::SQLite, CtDocEncrypt::True, filepath);
        ASSERT_STREQ("b\\test.ctxx", filepath.c_str());
        CtMiscUtil::filepath_extension_fix(CtDocType::None, CtDocEncrypt::False, filepath);
        ASSERT_STREQ("b\\test", filepath.c_str());
    }
}

TEST(MiscUtilsGroup, get__uri_type)
{
    ASSERT_TRUE(CtMiscUtil::get_uri_type("https://google.com") == CtMiscUtil::URI_TYPE::WEB_URL);
    ASSERT_TRUE(CtMiscUtil::get_uri_type("http://google.com") == CtMiscUtil::URI_TYPE::WEB_URL);

    ASSERT_TRUE(CtMiscUtil::get_uri_type("/home") == CtMiscUtil::URI_TYPE::LOCAL_FILEPATH);
    ASSERT_TRUE(CtMiscUtil::get_uri_type("C:\\\\windows") == CtMiscUtil::URI_TYPE::LOCAL_FILEPATH);
    ASSERT_TRUE(CtMiscUtil::get_uri_type(UT::unitTestsDataDir) == CtMiscUtil::URI_TYPE::LOCAL_FILEPATH);

    ASSERT_TRUE(CtMiscUtil::get_uri_type("smb://localhost") == CtMiscUtil::URI_TYPE::UNKNOWN);
    ASSERT_TRUE(CtMiscUtil::get_uri_type("my invalid uri") == CtMiscUtil::URI_TYPE::UNKNOWN);
}

TEST(MiscUtilsGroup, mime__type_contains)
{
// some tests don't work on TRAVIS with WIN32
#if !(defined(_TRAVIS) && defined(_WIN32))
    ASSERT_TRUE(CtMiscUtil::mime_type_contains(UT::unitTestsDataDir+"/mimetype_txt.txt", "text/"));
    ASSERT_TRUE(CtMiscUtil::mime_type_contains(UT::unitTestsDataDir+"/mimetype_html.html", "html"));

// test doesn't work on WIN32 and MacOS
#if !(defined(_WIN32) || defined(__APPLE__))
    ASSERT_TRUE(CtMiscUtil::mime_type_contains(UT::unitTestsDataDir+"/mimetype_cpp.cpp", "text/"));
#endif

    ASSERT_TRUE(!CtMiscUtil::mime_type_contains(UT::unitTestsDataDir+"/mimetype_ctb.ctb", "text/"));
#endif
}

TEST(MiscUtilsGroup, text_file_set_contents_add_cr_on_win)
{
    fs::path test_file_path = fs::path{UT::unitTestsDataDir} / fs::path{"test_file_line_endings.txt"};
    const std::string text_file_orig{"one\ntwo\nthree\nfour"};
#if defined(_WIN32)
    const std::string text_file_expected{"one\r\ntwo\r\nthree\r\nfour"};
#else // !_WIN32
    const std::string text_file_expected{text_file_orig};
#endif // !_WIN32
    CtMiscUtil::text_file_set_contents_add_cr_on_win(test_file_path.string(), text_file_orig);
    ASSERT_STREQ(text_file_expected.c_str(), Glib::file_get_contents(test_file_path.string()).c_str());
}

TEST(MiscUtilsGroup, parallel_for)
{
    auto check_range_in_vec = [](const std::vector<int>& vec, const size_t& first, const size_t& last) -> bool {
        for (size_t i = 0; i < vec.size(); ++i) {
            if (i >= first && i < last) {
                if (vec[i] != 1)
                    return false;
            } else if (vec[i] != 0)
                return false;
        }
        return true;
    };

    // test check_range_in_vec
    std::vector<int> vec(4, 0);
    ASSERT_TRUE(check_range_in_vec(vec, 0, 0) == true);
    ASSERT_TRUE(check_range_in_vec(vec, 0, 1) == false);
    vec[1] = 1;
    ASSERT_TRUE(check_range_in_vec(vec, 1, 1) == false);
    ASSERT_TRUE(check_range_in_vec(vec, 1, 2) == true);
    vec[1] = 2;
    ASSERT_TRUE(check_range_in_vec(vec, 1, 1) == false);
    ASSERT_TRUE(check_range_in_vec(vec, 1, 2) == false);

    // parallel_for splits the given range on slices, one slice per thread.
    // The formula to calculate slices is not simple, so the unit test checks that every element
    // in the given range is processed, processed only once, no one is skipped,
    // and elements that are out of the range should not be touched.
    // To be sure, it is checked for different combinations of ranges, including empty range.
    size_t vec_len = 30;
    for (size_t first = 0; first < vec_len; ++first)
        for (size_t last = first; last < vec_len; ++last)
        {
            std::vector<int> vec(vec_len + 1, 0);
            CtMiscUtil::parallel_for(first, last, [&](size_t index){
                vec[index] += 1;
            });
            ASSERT_TRUE(check_range_in_vec(vec, first, last));
        }
}

TEST(MiscUtilsGroup, get_link_entry_from_property)
{
    ASSERT_EQ(CtLinkType::Webs, CtMiscUtil::get_link_entry_from_property("webs https://example.com").type);
    ASSERT_STREQ("https://example.com", CtMiscUtil::get_link_entry_from_property("webs https://example.com").webs.c_str());
    ASSERT_EQ(CtLinkType::File, CtMiscUtil::get_link_entry_from_property("file L2hvbWUvZm9vL2Jhcgo=").type);
    ASSERT_STREQ("/home/foo/bar\n", CtMiscUtil::get_link_entry_from_property("file L2hvbWUvZm9vL2Jhcgo=").file.c_str());
    ASSERT_EQ(CtLinkType::Fold, CtMiscUtil::get_link_entry_from_property("fold L2hvbWUvZm9vL2Jhcgo=").type);
    ASSERT_STREQ("/home/foo/bar\n", CtMiscUtil::get_link_entry_from_property("fold L2hvbWUvZm9vL2Jhcgo=").fold.c_str());
    ASSERT_EQ(CtLinkType::Node, CtMiscUtil::get_link_entry_from_property("node 2 hi hi").type);
    ASSERT_TRUE(CtMiscUtil::get_link_entry_from_property("node 2 hi hi").node_id == 2);
    ASSERT_STREQ("hi hi", CtMiscUtil::get_link_entry_from_property("node 2 hi hi").anch.c_str());

    ASSERT_EQ(CtLinkType::None, CtMiscUtil::get_link_entry_from_property("").type);
    ASSERT_EQ(CtLinkType::None, CtMiscUtil::get_link_entry_from_property("https://example.com").type);
    ASSERT_EQ(CtLinkType::None, CtMiscUtil::get_link_entry_from_property("/home/foo/bar").type);
    ASSERT_EQ(CtLinkType::None, CtMiscUtil::get_link_entry_from_property("home https://example.com").type);
}

TEST(MiscUtilsGroup, get_is_camel_case)
{
    Glib::init();
    // I'm struggling to Glib::wrap the GtkSourceBuffer from here, this is otherwise incorrect and should
    // never be used in application code as all text buffers must be source buffers
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = Gtk::TextBuffer::create();
    {
        const std::string notcamelcase{"notcamelcase"};
        pTextBuffer->set_text(notcamelcase);
        ASSERT_FALSE(CtTextIterUtil::get_is_camel_case(pTextBuffer->begin(), notcamelcase.size()));
    }
    {
        const std::string yesCamel1{"yesCamel1"};
        pTextBuffer->set_text(yesCamel1);
        ASSERT_TRUE(CtTextIterUtil::get_is_camel_case(pTextBuffer->begin(), yesCamel1.size()));
    }
    {
        const std::string yesCamel2{"YesCamel2"};
        pTextBuffer->set_text(yesCamel2);
        ASSERT_TRUE(CtTextIterUtil::get_is_camel_case(pTextBuffer->begin(), yesCamel2.size()));
    }
}

TEST(MiscUtilsGroup, gtk_pango_find_base_dir)
{
    ASSERT_EQ(PANGO_DIRECTION_LTR, CtStrUtil::gtk_pango_find_base_dir("Test 123", -1));
    ASSERT_EQ(PANGO_DIRECTION_RTL, CtStrUtil::gtk_pango_find_base_dir("זה טקסט שנכתב בעברית, מימין לשמאל, עם סימני פיסוק! וגם; מספרים כמו", -1));
}

TEST(MiscUtilsGroup, gtk_pango_find_start_of_dir)
{
    ASSERT_EQ(0, CtStrUtil::gtk_pango_find_start_of_dir("Test 123", PANGO_DIRECTION_LTR));
    ASSERT_EQ(-1, CtStrUtil::gtk_pango_find_start_of_dir("Test 123", PANGO_DIRECTION_RTL));
    ASSERT_EQ(0, CtStrUtil::gtk_pango_find_start_of_dir("זה טקסט שנכתב בעברית, מימין לשמאל, עם סימני פיסוק! וגם; מספרים כמו", PANGO_DIRECTION_RTL));
    ASSERT_EQ(-1, CtStrUtil::gtk_pango_find_start_of_dir("זה טקסט שנכתב בעברית, מימין לשמאל, עם סימני פיסוק! וגם; מספרים כמו", PANGO_DIRECTION_LTR));
    ASSERT_EQ(8, CtStrUtil::gtk_pango_find_start_of_dir("Test 123" "עִבְרִית", PANGO_DIRECTION_RTL));
    ASSERT_EQ(16, CtStrUtil::gtk_pango_find_start_of_dir("עִבְרִית" "Test 123", PANGO_DIRECTION_LTR));
}

TEST(MiscUtilsGroup, contains_words)
{
    ASSERT_TRUE(CtStrUtil::contains_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"due"}, Glib::ustring{"tre"}}));
    ASSERT_FALSE(CtStrUtil::contains_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"tre"}, Glib::ustring{"quattro"}}));
    ASSERT_TRUE(CtStrUtil::contains_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"tre"}, Glib::ustring{"quattro"}}, false/*require_all*/));
    ASSERT_FALSE(CtStrUtil::contains_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"quattro"}, Glib::ustring{"cinque"}}, false/*require_all*/));
}

TEST(MiscUtilsGroup, highlight_words)
{
    ASSERT_STREQ("uno <b>due</b> <b>tre</b>", CtStrUtil::highlight_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"due"}, Glib::ustring{"tre"}}).c_str());
    ASSERT_STREQ("uno <u>due</u> <u>tre</u>", CtStrUtil::highlight_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"due"}, Glib::ustring{"tre"}}, "u").c_str());
    ASSERT_STREQ("uno <b>due</b> <b>tre</b>", CtStrUtil::highlight_words(Glib::ustring{"uno due tre"}, {Glib::ustring{"tre"}, Glib::ustring{"due"}}).c_str());
}

TEST(MiscUtilsGroup, rgb_contrast_and_luminance)
{
    Gdk::RGBA white{"#ffffff"};
    Gdk::RGBA black{"#000000"};
    Gdk::RGBA dark_bg{"#2b2b2b"};

    // Luminance checks
    ASSERT_NEAR(1.0, CtRgbUtil::get_relative_luminance(white), 0.001);
    ASSERT_NEAR(0.0, CtRgbUtil::get_relative_luminance(black), 0.001);

    // Contrast ratio checks
    ASSERT_NEAR(21.0, CtRgbUtil::get_contrast_ratio(white, black), 0.1);
    ASSERT_NEAR(1.0, CtRgbUtil::get_contrast_ratio(white, white), 0.001);

    // High contrast already: dark red on white
    Gdk::RGBA dark_red{"#800000"};
    Gdk::RGBA dark_red_res = CtRgbUtil::ensure_contrast(dark_red, white, 3.5);
    ASSERT_GE(CtRgbUtil::get_contrast_ratio(dark_red_res, white), 3.5);

    // Low contrast light colors on white (Dracula yellow and cyan from dark themes)
    Gdk::RGBA dracula_yellow{"#f1fa8c"};
    ASSERT_LT(CtRgbUtil::get_contrast_ratio(dracula_yellow, white), 2.0);
    Gdk::RGBA adjusted_yellow = CtRgbUtil::ensure_contrast(dracula_yellow, white, 3.5);
    ASSERT_GE(CtRgbUtil::get_contrast_ratio(adjusted_yellow, white), 3.5);

    Gdk::RGBA dracula_cyan{"#8be9fd"};
    ASSERT_LT(CtRgbUtil::get_contrast_ratio(dracula_cyan, white), 2.0);
    Gdk::RGBA adjusted_cyan = CtRgbUtil::ensure_contrast(dracula_cyan, white, 3.5);
    ASSERT_GE(CtRgbUtil::get_contrast_ratio(adjusted_cyan, white), 3.5);

    // Low contrast dark colors on dark background (Dark blue on #2b2b2b)
    Gdk::RGBA dark_blue{"#000080"};
    ASSERT_LT(CtRgbUtil::get_contrast_ratio(dark_blue, dark_bg), 2.0);
    Gdk::RGBA adjusted_blue = CtRgbUtil::ensure_contrast(dark_blue, dark_bg, 3.5);
    ASSERT_GE(CtRgbUtil::get_contrast_ratio(adjusted_blue, dark_bg), 3.5);
}

TEST(MiscUtilsGroup, config_imageSizeUnitPixels_roundtrip)
{
    const std::string tmpPath = Glib::build_filename(Glib::get_tmp_dir(), "ct_test_config.cfg");

    {
        CtConfig cfgWrite{tmpPath};
        ASSERT_FALSE(cfgWrite.imageSizeUnitPixels) << "default must be false (percentage)";
        cfgWrite.imageSizeUnitPixels = true;
        ASSERT_TRUE(cfgWrite.write_to_file(tmpPath));
    }
    {
        CtConfig cfgRead{tmpPath};
        EXPECT_TRUE(cfgRead.imageSizeUnitPixels) << "persisted value must survive round-trip";
    }

    g_remove(tmpPath.c_str());
}

TEST(MiscUtilsGroup, docmodel_version_split)
{
    using Version = std::vector<gint64>;
    // the program and a release tag
    ASSERT_EQ((Version{1, 7, 4, 23}), CtStrUtil::docmodel_version_split("1.7.4+docmodel23"));
    ASSERT_EQ((Version{1, 7, 4, 23}), CtStrUtil::docmodel_version_split("\"tag_name\":\"v1.7.4-docmodel.23\",\"name\":\"v9.9.9-docmodel.99\""));
    // the original CherryTree and others
    ASSERT_TRUE(CtStrUtil::docmodel_version_split("1.7.4").empty());
    ASSERT_TRUE(CtStrUtil::docmodel_version_split("").empty());
    // compared as numbers, on either part
    ASSERT_LT(CtStrUtil::docmodel_version_split("1.7.4+docmodel9"), CtStrUtil::docmodel_version_split("v1.7.4-docmodel.10"));
    ASSERT_LT(CtStrUtil::docmodel_version_split("1.7.2+docmodel18"), CtStrUtil::docmodel_version_split("v1.7.3-docmodel.19"));
    ASSERT_LT(CtStrUtil::docmodel_version_split("1.9.0+docmodel30"), CtStrUtil::docmodel_version_split("v1.10.0-docmodel.31"));
}

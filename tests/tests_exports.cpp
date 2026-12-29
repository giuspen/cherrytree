/*
 * tests_exports.cpp
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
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

#include "ct_app.h"
#include "ct_misc_utils.h"
#include "tests_common.h"
#include <algorithm>
#include <sstream>

class TestCtApp : public CtApp
{
public:
    TestCtApp()
#if GTKMM_MAJOR_VERSION >= 4
     : CtApp{"_test_exports", Gio::Application::Flags::NON_UNIQUE}
#else
     : CtApp{"_test_exports", Gio::APPLICATION_NON_UNIQUE}
#endif
    {
        _no_gui = true;
        _on_startup(); // so that _uCtTmp is ready straight away
    }
    CtTmp* getCtTmp() { return _uCtTmp.get(); }
    void register_args(const std::vector<std::string>* pVecArgs) { _pVecArgs = pVecArgs; }

private:
    void on_activate() final;

    const std::vector<std::string>* _pVecArgs{nullptr};
};

void TestCtApp::on_activate()
{
    // NOTE: on windows/msys2 unit tests the passed arguments do not work so we end up here
    ASSERT_TRUE(_pVecArgs);
    if (_pVecArgs->at(2) == "--export_to_txt_dir") {
        _export_to_txt_dir = _pVecArgs->at(3);
    }
    else if (_pVecArgs->at(2) == "--export_to_pdf_dir") {
        _export_to_pdf_dir = _pVecArgs->at(3);
    }
    else if (_pVecArgs->at(2) == "--export_to_html_dir") {
        _export_to_html_dir = _pVecArgs->at(3);
    }
    if (std::find(_pVecArgs->begin(), _pVecArgs->end(), "--export_single_file") != _pVecArgs->end()) {
        _export_single_file = true;
    }
    Glib::RefPtr<Gio::File> rFile =  Gio::File::create_for_path(_pVecArgs->at(1));
    Gio::Application::type_vec_files files{rFile};
    on_open(files, "");
}

enum class ExportType { None, Txt, Pdf, Html };

static std::string pdf_with_inflated_streams(const std::string& pdf)
{
    std::string result = pdf;
    size_t pos = 0;
    while ((pos = pdf.find("\nstream\n", pos)) != std::string::npos) {
        pos += 8;
        const size_t end = pdf.find("\nendstream", pos);
        if (end == std::string::npos) break;
        GZlibDecompressor* decompressor = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
        std::string inflated;
        size_t inputPos = pos;
        for (;;) {
            char buffer[4096];
            gsize bytesRead = 0, bytesWritten = 0;
            GError* error = nullptr;
            const GConverterResult converted = g_converter_convert(
                G_CONVERTER(decompressor), pdf.data() + inputPos, end - inputPos,
                buffer, sizeof(buffer), G_CONVERTER_INPUT_AT_END, &bytesRead, &bytesWritten, &error);
            inputPos += bytesRead;
            inflated.append(buffer, bytesWritten);
            if (error) g_error_free(error);
            if (converted == G_CONVERTER_FINISHED) {
                result += inflated;
                break;
            }
            if (converted == G_CONVERTER_ERROR || (bytesRead == 0 && bytesWritten == 0)) break;
        }
        g_object_unref(decompressor);
        pos = end + 1;
    }
    return result;
}

// x of the text in the page, as set by the Tm and Td operators
static std::vector<double> pdf_text_positions(const std::string& pdfContents)
{
    std::vector<double> positions;
    std::vector<double> operands;
    double scale{1}, x{0};
    std::istringstream stream{pdfContents};
    stream.imbue(std::locale::classic());
    std::string token;
    while (stream >> token) {
        char* pEnd{nullptr};
        const double number = g_ascii_strtod(token.c_str(), &pEnd);
        if (pEnd != token.c_str() && *pEnd == '\0') {
            operands.push_back(number);
            continue;
        }
        if (token == "Tm" && operands.size() >= 6) {
            scale = operands[operands.size()-6];
            x = operands[operands.size()-2];
            positions.push_back(x);
        }
        else if (token == "Td" && operands.size() >= 2) {
            x += scale * operands[operands.size()-2];
            positions.push_back(x);
        }
        operands.clear();
    }
    return positions;
}

class ExportsMultipleParametersTests : public ::testing::TestWithParam<std::tuple<std::string, std::string>>
{
};

TEST_P(ExportsMultipleParametersTests, ChecksExports)
{
    TestCtApp testCtApp{};
    const std::string inDocPath = std::get<0>(GetParam());
    const std::string exportSwitch = std::get<1>(GetParam());
    fs::path tmpDirpath = testCtApp.getCtTmp()->getHiddenDirPath("UT");
    fs::path tmpFilepath;
    ExportType exportType{ExportType::None};
    if (exportSwitch.find("txt") != std::string::npos) {
        exportType = ExportType::Txt;
        tmpFilepath = tmpDirpath / (Glib::path_get_basename(inDocPath)+".txt");
    }
    else if (exportSwitch.find("pdf") != std::string::npos) {
        exportType = ExportType::Pdf;
        tmpFilepath = tmpDirpath / (Glib::path_get_basename(inDocPath)+".pdf");
    }
    else if (exportSwitch.find("html") != std::string::npos) {
        exportType = ExportType::Html;
        tmpFilepath = tmpDirpath / (Glib::path_get_basename(inDocPath)+"_HTML") / "index.html";
    }
    ASSERT_FALSE(ExportType::None == exportType);
    const std::vector<std::string> vec_args{"cherrytree", inDocPath, exportSwitch, tmpDirpath.string(), "--export_single_file"};
    testCtApp.register_args(&vec_args);
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    testCtApp.run(vec_args.size(), pp_args);
    ASSERT_TRUE(fs::is_regular_file(tmpFilepath));
    if (ExportType::Txt == exportType) {
        std::string expectTxt_path{Glib::build_filename(UT::unitTestsDataDir, "test.export.txt")};
        std::string expectTxt = inDocPath == UT::testMultiFileSourCherry ? "# ChatGPT\nPARSING ERROR\n\n" : Glib::file_get_contents(expectTxt_path);
        std::string resultTxt = Glib::file_get_contents(tmpFilepath.string());
        ASSERT_FALSE(resultTxt.empty());
        //g_file_set_contents(Glib::build_filename(UT::unitTestsDataDir, "test.export.txtt").c_str(), resultTxt.c_str(), -1, NULL);
#if defined(_WIN32)
        ASSERT_STREQ(str::replace(expectTxt, "\n", "\r\n").c_str(), resultTxt.c_str());
#else
        ASSERT_STREQ(expectTxt.c_str(), resultTxt.c_str());
#endif
    }
    else if (ExportType::Pdf == exportType) {
        ASSERT_NE(0, fs::file_size(tmpFilepath));
        const std::string resultPdf = Glib::file_get_contents(tmpFilepath.string());
        ASSERT_NE(resultPdf.rfind("%%EOF"), std::string::npos);
        if (Glib::path_get_basename(inDocPath) == "test_pdf_unicode_link.ctd") {
            const std::string pdfContents = pdf_with_inflated_streams(resultPdf);
            EXPECT_EQ(pdfContents.find("non_supported_encoding"), std::string::npos);
#ifdef _WIN32
            EXPECT_NE(pdfContents.find("/URI (file:///D:/foo/bar%20\\(r%C3%A9sum%C3%A9\\).txt)"), std::string::npos);
            EXPECT_NE(pdfContents.find("/URI (file:///C:/foo/bar%20\\(r%C3%A9sum%C3%A9\\).txt)"), std::string::npos);
            EXPECT_NE(pdfContents.find("/URI (file:///C:/foo/a%23b&c%27d%25.txt)"), std::string::npos);
            EXPECT_NE(pdfContents.find("/URI (relative/r%C3%A9sum%C3%A9.txt)"), std::string::npos);
#else
            EXPECT_NE(pdfContents.find("/URI (D:%5Cfoo%5Cbar%20%28r%C3%A9sum%C3%A9%29.txt)"), std::string::npos);
            EXPECT_NE(pdfContents.find("/URI (C:%5Cfoo%5Ca%23b%26c%27d%25.txt)"), std::string::npos);
            EXPECT_NE(pdfContents.find("/URI (relative%5Cr%C3%A9sum%C3%A9.txt)"), std::string::npos);
#endif
        }
        else if (Glib::path_get_basename(inDocPath) == "test_pdf_justification.ctd") {
            // page number "1/1", node title, 3 lines of the same text (left, center, right),
            // and a right-justified codebox sharing the preceding justification tag
            const std::vector<double> positions = pdf_text_positions(pdf_with_inflated_streams(resultPdf));
            ASSERT_EQ(6u, positions.size());
            const double left_x = positions[2];
            const double center_x = positions[3];
            const double right_x = positions[4];
            const double codebox_x = positions[5];
            EXPECT_NEAR(positions[1], left_x, 1);
            EXPECT_GT(right_x - left_x, 200);
            EXPECT_NEAR(center_x, (left_x + right_x) / 2, 2);
            // the 150px right-justified codebox must start far to the right of left_x
            EXPECT_GT(codebox_x - left_x, 200);
        }
        else if (Glib::path_get_basename(inDocPath) == "test_pdf_mixed_directions.ctd") {
            // page number "1/1", node title, and one line with a right to left word followed by a left to right one
            const std::vector<double> positions = pdf_text_positions(pdf_with_inflated_streams(resultPdf));
            EXPECT_EQ(4u, positions.size());
        }
    }
    else if (ExportType::Html == exportType) {
        std::string expectHtml_path{Glib::build_filename(UT::unitTestsDataDir, "test.export.html")};
        std::string expectHtml = str::replace(Glib::file_get_contents(expectHtml_path),
                                              "_REPLACE_TITLE_",
                                              Glib::path_get_basename(inDocPath));
        std::string resultHtml = Glib::file_get_contents(tmpFilepath.string());
        ASSERT_FALSE(resultHtml.empty());
        //g_file_set_contents(Glib::build_filename(UT::unitTestsDataDir, "test.export.htmll").c_str(), resultHtml.c_str(), -1, NULL);
        ASSERT_STREQ(expectHtml.c_str(), resultHtml.c_str());
    }
    if (ExportType::Html != exportType) {
        ASSERT_TRUE(fs::remove(tmpFilepath));
        ASSERT_FALSE(fs::is_regular_file(tmpFilepath));
    }
    g_strfreev(pp_args);
}

INSTANTIATE_TEST_CASE_P(
        ExportsTests,
        ExportsMultipleParametersTests,
        ::testing::Values(
            std::make_tuple(UT::testCtbDocPath, "--export_to_txt_dir"),
            std::make_tuple(UT::testCtdDocPath, "--export_to_txt_dir"),
            std::make_tuple(UT::testCtbDocPath, "--export_to_pdf_dir"),
            std::make_tuple(UT::testCtdDocPath, "--export_to_pdf_dir"),
            std::make_tuple(Glib::build_filename(UT::unitTestsDataDir, "test_pdf_unicode_link.ctd"), "--export_to_pdf_dir"),
            std::make_tuple(Glib::build_filename(UT::unitTestsDataDir, "test_pdf_justification.ctd"), "--export_to_pdf_dir"),
            std::make_tuple(Glib::build_filename(UT::unitTestsDataDir, "test_pdf_mixed_directions.ctd"), "--export_to_pdf_dir"),
            std::make_tuple(UT::testCtbDocPath, "--export_to_html_dir"),
            std::make_tuple(UT::testCtdDocPath, "--export_to_html_dir"),
            std::make_tuple(UT::testMultiFileSourCherry, "--export_to_txt_dir"))
);

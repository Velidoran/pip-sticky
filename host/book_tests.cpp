// Unit tests for the book code (pip_books) and the Reader's screens.
// Run: ctest --test-dir host/build (or host/build/pip_book_tests).
// With PIP_TEST_BOOK=path/to/book.epub set, a real book is checked too.
#include <sys/resource.h>
#include <unistd.h>
#include <zlib.h>

#ifdef PIP_HAVE_LIBJPEG
#include <cstdio>

#include <jpeglib.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "pip/books/book.h"
#include "pip/books/cover.h"
#include "pip/books/epub.h"
#include "pip/books/flatten.h"
#include "pip/books/inflate.h"
#include "pip/books/jpeg.h"
#include "pip/books/layout.h"
#include "pip/books/places.h"
#include "pip/state/screen.h"
#include "pip/books/xml.h"
#include "pip/books/zip.h"
#include "pip/gfx/canvas.h"
#include "pip/gfx/font.h"
#include "pip/pet/engine.h"
#include "pip/focus/timer.h"
#include "pip/ui/reader_fonts.h"
#include "pip/ui/reader_screen.h"
#include "pip/ui/refresh.h"
#include "pip/ui/screens.h"
#include "pip/ui/shell.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

namespace books = pip::books;
using books::text::Kind;

// --- Helpers ---

std::string kind(Kind k)
{
    return std::string(1, static_cast<char>(books::text::kKindBase + static_cast<int>(k)));
}

// Records parser events as text: <name a=v>, </name>, [text].
struct Recorder : books::XmlHandler {
    std::string log;
    void start(std::string_view name, const std::vector<books::XmlAttribute> &attributes, bool empty) override
    {
        log += "<" + std::string(name);
        for (const auto &a : attributes) {
            log += " " + a.name + "=" + a.value;
        }
        log += empty ? "/>" : ">";
    }
    void end(std::string_view name) override { log += "</" + std::string(name) + ">"; }
    void text(std::string_view text) override
    {
        // Adjacent pieces of one run of text join up.
        if (!log.empty() && log.back() == ']') {
            log.pop_back();
            log += std::string(text) + "]";
        } else {
            log += "[" + std::string(text) + "]";
        }
    }
};

std::string parse_whole(std::string_view xml)
{
    Recorder r;
    books::XmlParser parser(r);
    parser.feed(xml.data(), xml.size());
    parser.finish();
    return r.log;
}

std::string parse_bytewise(std::string_view xml)
{
    Recorder r;
    books::XmlParser parser(r);
    for (char c : xml) {
        parser.feed(&c, 1);
    }
    parser.finish();
    return r.log;
}

std::string raw_deflate(const std::string &data)
{
    z_stream z{};
    deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
    std::string out(compressBound(static_cast<uLong>(data.size())) + 64, '\0');
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    z.avail_in = static_cast<uInt>(data.size());
    z.next_out = reinterpret_cast<Bytef *>(out.data());
    z.avail_out = static_cast<uInt>(out.size());
    deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return out;
}

void put16(std::string &s, uint32_t v)
{
    s.push_back(static_cast<char>(v & 0xFF));
    s.push_back(static_cast<char>((v >> 8) & 0xFF));
}

void put32(std::string &s, uint32_t v)
{
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
}

struct ZipItem {
    std::string name;
    std::string data;
    bool deflate = true;
    uint32_t crc_xor = 0;     // to damage the CRC
    uint32_t size_delta = 0;  // to understate the size
    uint16_t flags = 0;
};

std::string make_zip(const std::vector<ZipItem> &items)
{
    std::string out;
    std::string central;
    for (const ZipItem &item : items) {
        const uint32_t crc = books::crc32(0, item.data.data(), item.data.size()) ^ item.crc_xor;
        const std::string stored = item.deflate ? raw_deflate(item.data) : item.data;
        const uint32_t size = static_cast<uint32_t>(item.data.size()) - item.size_delta;
        const uint32_t offset = static_cast<uint32_t>(out.size());
        const uint16_t method = item.deflate ? 8 : 0;
        put32(out, 0x04034b50);
        put16(out, 20);
        put16(out, item.flags);
        put16(out, method);
        put32(out, 0);
        put32(out, crc);
        put32(out, static_cast<uint32_t>(stored.size()));
        put32(out, size);
        put16(out, static_cast<uint32_t>(item.name.size()));
        put16(out, 0);
        out += item.name;
        out += stored;
        put32(central, 0x02014b50);
        put16(central, 20);
        put16(central, 20);
        put16(central, item.flags);
        put16(central, method);
        put32(central, 0);
        put32(central, crc);
        put32(central, static_cast<uint32_t>(stored.size()));
        put32(central, size);
        put16(central, static_cast<uint32_t>(item.name.size()));
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, 0);
        put32(central, offset);
        central += item.name;
    }
    const uint32_t directory = static_cast<uint32_t>(out.size());
    out += central;
    put32(out, 0x06054b50);
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<uint32_t>(items.size()));
    put16(out, static_cast<uint32_t>(items.size()));
    put32(out, static_cast<uint32_t>(central.size()));
    put32(out, directory);
    put16(out, 0);
    return out;
}

const char kContainer[] = R"(<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>)";

const char kPackage[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:title>A  Small
       Book</dc:title>
    <dc:creator>Ann Author</dc:creator>
    <dc:language>en</dc:language>
    <meta name="cover" content="cover-img"/>
  </metadata>
  <manifest>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
    <item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
    <item id="cover-img" href="images/cover.jpg" media-type="image/jpeg"/>
    <item id="c1" href="Text/chapter%201.xhtml" media-type="application/xhtml+xml"/>
    <item id="c2" href="Text/chapter2.xhtml" media-type="application/xhtml+xml"/>
    <item id="notes" href="Text/notes.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine toc="ncx">
    <itemref idref="c1"/>
    <itemref idref="notes" linear="no"/>
    <itemref idref="c2"/>
  </spine>
</package>)";

const char kNav[] = R"(<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body>
<nav epub:type="landmarks"><ol><li><a href="Text/chapter%201.xhtml">Start</a></li></ol></nav>
<nav epub:type="toc"><h1>Contents</h1><ol>
  <li><a href="Text/chapter%201.xhtml#one">Chapter
      One</a>
    <ol><li><a href="Text/chapter%201.xhtml#one-b">A Part</a></li></ol></li>
  <li><a href="Text/chapter2.xhtml">Chapter Two</a></li>
  <li><a href="Text/chapter2.xhtml#missing">Lost</a></li>
</ol></nav></body></html>)";

const char kNcx[] = R"(<ncx><navMap>
<navPoint id="a"><navLabel><text>NCX One</text></navLabel><content src="Text/chapter%201.xhtml#one"/></navPoint>
</navMap></ncx>)";

std::string chapter_one()
{
    std::string text = R"(<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Ignored</title><style>p { color: red }</style></head>
<body><h1 id="one">Chapter One</h1>
<p>It was a <i>dark</i> and stormy night&#8212;the rain fell &amp; fell.</p>
)";
    for (int i = 0; i < 40; ++i) {
        text += "<p>Paragraph " + std::to_string(i) +
                " of the first chapter, long enough to wrap over several lines on the page, with "
                "<em>some italic words</em> and <b>a bold one</b> in it.</p>\n";
    }
    text += R"(<h2 id="one-b">A Part</h2><p>The part begins.</p></body></html>)";
    return text;
}

const char kChapterTwo[] = R"(<html><body><h1>Chapter Two</h1><p>The second chapter.</p></body></html>)";

std::string small_epub(bool encrypted = false)
{
    std::vector<ZipItem> items = {
        {"mimetype", "application/epub+zip", false},
        {"META-INF/container.xml", kContainer},
        {"OEBPS/content.opf", kPackage},
        {"OEBPS/nav.xhtml", kNav},
        {"OEBPS/toc.ncx", kNcx},
        {"OEBPS/Text/chapter 1.xhtml", chapter_one()},
        {"OEBPS/Text/chapter2.xhtml", kChapterTwo},
        {"OEBPS/Text/notes.xhtml", "<html><body><p>Notes</p></body></html>"},
    };
    if (encrypted) {
        items.push_back({"META-INF/encryption.xml",
                         R"(<encryption><EncryptedData><CipherData><CipherReference URI="OEBPS/Text/chapter2.xhtml"/>
                            </CipherData></EncryptedData></encryption>)"});
    }
    return make_zip(items);
}

std::string flatten_one(std::string_view xhtml)
{
    books::StringSink out;
    books::Flattener flattener(out);
    flattener.begin_document();
    books::XmlParser parser(flattener);
    parser.feed(xhtml.data(), xhtml.size());
    parser.finish();
    flattener.end_document();
    return out.bytes;
}

// The characters a reader sees: no controls, kind bytes or spaces.
std::string visible(std::string_view text)
{
    std::string out;
    for (char c : text) {
        if (static_cast<unsigned char>(c) > 0x20) {
            out.push_back(c);
        }
    }
    return out;
}

std::string page_visible(const books::Page &page)
{
    std::string out;
    for (const auto &run : page.runs) {
        out += visible(page.chars.c_str() + run.text);
    }
    return out;
}

// A long book text with every kind of paragraph but items and soft hyphens.
std::string sample_text()
{
    std::string t;
    for (int chapter = 0; chapter < 6; ++chapter) {
        if (chapter > 0) {
            t += kind(Kind::PageBreak) + "\n";
        }
        t += kind(Kind::Heading) + "Chapter " + std::to_string(chapter + 1) + "\n";
        for (int p = 0; p < 14; ++p) {
            if (p == 0) {
                t += kind(Kind::Plain);
            }
            t += "Paragraph " + std::to_string(p) + " says something rather long-winded about the sea, the ship and ";
            t += "\x01the whale\x02, and then goes on\xE2\x80\x94" "at some length\xE2\x80\x94" "about it all, until ";
            t += "\x03" "the end" "\x04" " of the paragraph comes along at last.\n";
            if (p == 5) {
                t += kind(Kind::Quote) + "A quotation, set in from both sides, long enough to wrap twice or so.\n";
                t += kind(Kind::Verse) + "\xC2\xA0\xC2\xA0Roll on, thou deep\x0B" "and dark blue ocean, roll!\n";
                t += "\n";  // a blank line
                t += kind(Kind::Rule) + "\n";
                t += kind(Kind::Centered) + "* * *\n";
                t += kind(Kind::Subheading) + "A subheading\n";
            }
        }
    }
    t += "Supercalifragilisticexpialidociouslyunbreakablewordthatgoesonandonandonandonbeyondanyline end.\n";
    return t;
}

// --- Tests ---

void test_xml()
{
    CHECK(parse_whole("<p class=\"a\">Hi &amp; bye</p>") == "<p class=a>[Hi & bye]</p>");
    // Prefixes go from element names, case is folded, attributes keep theirs.
    CHECK(parse_whole("<dc:Title xml:lang='en'>T</dc:Title>") == "<title xml:lang=en>[T]</title>");
    CHECK(parse_whole("<br/><img src=x.png />") == "<br/><img src=x.png/>");
    // A ">" inside a quoted attribute doesn't end the tag.
    CHECK(parse_whole("<a title=\"a > b\">x</a>") == "<a title=a > b>[x]</a>");
    // Comments, processing instructions and DOCTYPEs vanish; CDATA is text.
    CHECK(parse_whole("<?xml version='1.0'?><!DOCTYPE html><!-- <p>no</p> --><p><![CDATA[a<b]]></p>") ==
          "<p>[a<b]</p>");
    // References: numeric, named (HTML's too), unknown kept, bare & kept.
    CHECK(parse_whole("<p>&#8212;&#x2014;&mdash;&nbsp;&eacute;&bogus; & x</p>") ==
          "<p>[\xE2\x80\x94\xE2\x80\x94\xE2\x80\x94\xC2\xA0\xC3\xA9&bogus; & x]</p>");
    // Not markup: a lone "<", and a tag that never closes.
    CHECK(parse_whole("<p>a < b</p>") == "<p>[a < b]</p>");
    CHECK(parse_whole("<p>x</p><unfinished") == "<p>[x]</p>[<unfinished]");
    // Any split of the input gives the same events.
    const std::string doc = chapter_one();
    CHECK(parse_bytewise(doc) == parse_whole(doc));
    const std::string tricky = "<p a='1>2'>caf\xC3\xA9 &eacute;&#233; <![CDATA[x]]> <!-- c --></p>";
    CHECK(parse_bytewise(tricky) == parse_whole(tricky));
}

void test_paths()
{
    std::string fragment;
    CHECK(books::resolve_href("OEBPS/Styles/", "../Text/ch%201.xhtml#x", &fragment) == "OEBPS/Text/ch 1.xhtml");
    CHECK(fragment == "x");
    CHECK(books::resolve_href("OEBPS/", "./a/./b.xhtml") == "OEBPS/a/b.xhtml");
    CHECK(books::resolve_href("OEBPS/", "/root.xhtml") == "root.xhtml");
    CHECK(books::resolve_href("", "../../escape.xhtml") == "escape.xhtml");
    CHECK(books::resolve_href("OEBPS/", "#only", &fragment).empty() && fragment == "only");
    CHECK(std::string(books::directory_of("OEBPS/Text/a.xhtml")) == "OEBPS/Text/");
    CHECK(books::directory_of("top.opf").empty());
    CHECK(books::tidy_label("  A \n\t  label ") == "A label");
}

// FileSource reads whole sectors from sector boundaries into its bounce
// buffer; any read at any offset must still give the file's own bytes.
void test_file_source()
{
    std::string data(70000, '\0');
    uint32_t seed = 12345;
    for (char &c : data) {
        seed = seed * 1103515245u + 12345u;
        c = static_cast<char>(seed >> 16);
    }
    FILE *file = std::tmpfile();
    CHECK(file != nullptr);
    if (file == nullptr) {
        return;
    }
    CHECK(std::fwrite(data.data(), 1, data.size(), file) == data.size());
    for (const size_t bounce_size : {100u, 512u, 1000u, 4096u}) {
        std::vector<uint8_t> bounce(bounce_size);
        books::FileSource source(file, bounce.data(), bounce.size());
        CHECK(source.size() == data.size());
        bool same = true;
        for (int i = 0; i < 400 && same; ++i) {
            seed = seed * 1103515245u + 12345u;
            const uint32_t offset = (seed >> 8) % (data.size() + 50);
            seed = seed * 1103515245u + 12345u;
            const size_t len = (seed >> 8) % 9000;
            std::vector<char> out(len + 1, 'x');
            const size_t got = source.read(offset, out.data(), len);
            const size_t expect = offset >= data.size() ? 0 : std::min(len, data.size() - offset);
            same = got == expect && (got == 0 || std::memcmp(out.data(), data.data() + offset, got) == 0) &&
                   out[len] == 'x';
        }
        CHECK(same);
        // Small reads in order come from the block already held.
        books::FileSource sequential(file, bounce.data(), bounce.size());
        const uint32_t before = sequential.file_reads();
        bool match = true;
        for (uint32_t at = 3; at < 3 + 8192; at += 30) {
            char piece[30];
            match = match && sequential.read(at, piece, sizeof(piece)) == sizeof(piece) &&
                    std::memcmp(piece, data.data() + at, sizeof(piece)) == 0;
        }
        CHECK(match);
        const size_t block = bounce_size >= 512 ? bounce_size / 512 * 512 : bounce_size;
        CHECK(sequential.file_reads() - before <= 8192 / block + 2);
    }
    std::fclose(file);

    // TextWindow keeps its tail when reading on.
    books::MemorySource memory(data);
    books::TextWindow window(memory, 32 * 1024);
    bool window_ok = true;
    for (uint32_t at = 0; at < data.size(); at += 1777) {
        const std::string_view w = window.at(at, 16 * 1024);
        const size_t expect = std::min<size_t>(16 * 1024, data.size() - at);
        window_ok = window_ok && w.size() == expect && w == std::string_view(data).substr(at, expect);
    }
    for (int back = 60000; back > 0; back -= 7000) {  // and going back
        const auto at = static_cast<uint32_t>(back);
        const std::string_view w = window.at(at, 16 * 1024);
        window_ok = window_ok && w == std::string_view(data).substr(at, w.size()) && !w.empty();
    }
    CHECK(window_ok);
}

void test_zip()
{
    const std::string big(100000, 'x');
    const std::string zip = make_zip({{"stored.txt", "hello", false}, {"big.txt", big}, {"Mixed/Case.TXT", "m"}});
    books::MemorySource source(zip);
    books::Zip archive;
    CHECK(archive.open(source) == books::Zip::Error::None);
    CHECK(archive.entries().size() == 3);
    books::Inflater inflater;
    CHECK(inflater.ready());
    std::string out;
    CHECK(archive.read("stored.txt", inflater, out, 1000) == books::Zip::Error::None && out == "hello");
    CHECK(archive.read("big.txt", inflater, out, 200000) == books::Zip::Error::None && out == big);
    CHECK(archive.read("big.txt", inflater, out, 1000) == books::Zip::Error::TooBig);
    CHECK(archive.find("mixed/case.txt") != nullptr);  // case is a fallback
    CHECK(archive.find("nothing") == nullptr);

    // Damage: a wrong CRC, an understated size, a cut-off file, garbage, encryption.
    const std::string bad_crc = make_zip({{"a", big, true, 1}});
    books::MemorySource bad_crc_source(bad_crc);
    CHECK(archive.open(bad_crc_source) == books::Zip::Error::None);
    CHECK(archive.read("a", inflater, out, 200000) == books::Zip::Error::Damaged);
    const std::string bomb = make_zip({{"a", big, true, 0, 50000}});
    books::MemorySource bomb_source(bomb);
    CHECK(archive.open(bomb_source) == books::Zip::Error::None);
    CHECK(archive.read("a", inflater, out, 200000) == books::Zip::Error::Damaged);
    std::string cut = make_zip({{"a", big}});
    cut.erase(40, 200);  // the directory still says where things were
    books::MemorySource cut_source(cut);
    if (archive.open(cut_source) == books::Zip::Error::None) {
        CHECK(archive.read("a", inflater, out, 200000) != books::Zip::Error::None);
    }
    books::MemorySource junk("this is not a zip file at all, really not");
    CHECK(archive.open(junk) == books::Zip::Error::NotZip);
    const std::string locked = make_zip({{"a", "secret", true, 0, 0, 1}});
    books::MemorySource locked_source(locked);
    CHECK(archive.open(locked_source) == books::Zip::Error::None);
    CHECK(archive.read("a", inflater, out, 1000) == books::Zip::Error::Unsupported);
    books::MemorySource empty("");
    CHECK(archive.open(empty) == books::Zip::Error::NotZip);

    // A directory far larger than 4,096 entries need isn't read into memory.
    std::string padded(5 * 1024 * 1024, '\0');
    put32(padded, 0x06054b50);
    put32(padded, 0);  // disk numbers
    put16(padded, 1);
    put16(padded, 1);
    put32(padded, 5 * 1024 * 1024);
    put32(padded, 0);
    put16(padded, 0);
    books::MemorySource padded_source(padded);
    CHECK(archive.open(padded_source) == books::Zip::Error::Damaged);

#ifndef __SANITIZE_ADDRESS__  // its shadow memory doesn't fit any limit
    // Too little memory for an entry is an error, not an abort. The entry says
    // it's 300 MB; the limit leaves about 100 MB.
    const uint32_t large = 300 * 1024 * 1024;
    const std::string huge = make_zip({{"cover.jpg", "x", true, 0, 1 - large}});
    books::MemorySource huge_source(huge);
    CHECK(archive.open(huge_source) == books::Zip::Error::None);
    long pages = 0;
    if (FILE *statm = std::fopen("/proc/self/statm", "r")) {
        CHECK(std::fscanf(statm, "%ld", &pages) == 1);
        std::fclose(statm);
    }
    rlimit before = {};
    CHECK(pages > 0 && getrlimit(RLIMIT_AS, &before) == 0);
    rlimit tight = before;
    tight.rlim_cur = static_cast<rlim_t>(pages) * static_cast<rlim_t>(sysconf(_SC_PAGESIZE)) + 100 * 1024 * 1024;
    CHECK(setrlimit(RLIMIT_AS, &tight) == 0);
    const books::Zip::Error refused = archive.read("cover.jpg", inflater, out, 0xFFFFFFFF);
    CHECK(setrlimit(RLIMIT_AS, &before) == 0);
    CHECK(refused == books::Zip::Error::NoMemory);
#endif
}

void test_epub()
{
    const std::string epub = small_epub();
    books::MemorySource source(epub);
    books::Zip zip;
    CHECK(zip.open(source) == books::Zip::Error::None);
    books::Inflater inflater;
    books::EpubInfo info;
    CHECK(books::read_epub(zip, inflater, info) == books::EpubError::None);
    CHECK(info.title == "A Small Book");
    CHECK(info.author == "Ann Author");
    CHECK(info.language == "en");
    CHECK(info.cover == "OEBPS/images/cover.jpg");
    // linear="no" leaves the notes out of reading order.
    CHECK(info.spine.size() == 2);
    CHECK(info.spine.size() == 2 && info.spine[0] == "OEBPS/Text/chapter 1.xhtml" &&
          info.spine[1] == "OEBPS/Text/chapter2.xhtml");
    // The EPUB 3 nav wins over the NCX; landmarks are not the contents.
    CHECK(info.toc.size() == 4);
    if (info.toc.size() == 4) {
        CHECK(info.toc[0].label == "Chapter One" && info.toc[0].fragment == "one" && info.toc[0].depth == 0);
        CHECK(info.toc[1].label == "A Part" && info.toc[1].depth == 1);
        CHECK(info.toc[2].path == "OEBPS/Text/chapter2.xhtml" && info.toc[2].fragment.empty());
    }

    // Without a nav document, the NCX.
    std::string package = kPackage;
    package.replace(package.find(" properties=\"nav\""), std::strlen(" properties=\"nav\""), "");
    const std::string ncx_book = make_zip({{"META-INF/container.xml", kContainer},
                                           {"OEBPS/content.opf", package},
                                           {"OEBPS/toc.ncx", kNcx},
                                           {"OEBPS/Text/chapter 1.xhtml", chapter_one()},
                                           {"OEBPS/Text/chapter2.xhtml", kChapterTwo}});
    books::MemorySource ncx_source(ncx_book);
    CHECK(zip.open(ncx_source) == books::Zip::Error::None);
    CHECK(books::read_epub(zip, inflater, info) == books::EpubError::None);
    CHECK(info.toc.size() == 1 && info.toc[0].label == "NCX One" && info.toc[0].fragment == "one");

    const std::string locked = small_epub(true);
    books::MemorySource locked_source(locked);
    CHECK(zip.open(locked_source) == books::Zip::Error::None);
    CHECK(books::read_epub(zip, inflater, info) == books::EpubError::Locked);

    const std::string no_container = make_zip({{"mimetype", "application/epub+zip", false}});
    books::MemorySource no_container_source(no_container);
    CHECK(zip.open(no_container_source) == books::Zip::Error::None);
    CHECK(books::read_epub(zip, inflater, info) == books::EpubError::NoPackage);

    std::string title;
    std::string author;
    CHECK(books::peek_epub(source, inflater, title, author) && title == "A Small Book" && author == "Ann Author");
}

void test_flatten()
{
    const std::string plain = kind(Kind::Plain);
    CHECK(flatten_one("<html><head><title>x</title><style>p{}</style></head><body>"
                      "<p>Hello   <i>big</i>\n world</p></body></html>") == plain + "Hello \x01" "big \x02world\n");
    // The first paragraph under a heading or at the start has no indent; the rest do.
    CHECK(flatten_one("<p>One.</p><p>Two.</p>") == plain + "One.\nTwo.\n");
    CHECK(flatten_one("<h2>Chapter 1</h2><p>Text</p>") == kind(Kind::Heading) + "Chapter 1\n" + plain + "Text\n");
    CHECK(flatten_one("<h4>Small</h4>") == kind(Kind::Subheading) + "Small\n");
    // Line breaks: inside a paragraph, at its end (dropped), and as blank lines (one at a time).
    CHECK(flatten_one("<p>a<br/>b</p>") == plain + "a\x0B" "b\n");
    CHECK(flatten_one("<p>a<br/></p>") == plain + "a\n");
    CHECK(flatten_one("<p>x</p><p><br/></p><p><br/></p><p>y</p>") == plain + "x\n\ny\n");
    // <pre> keeps its indent as no-break spaces and its lines.
    CHECK(flatten_one("<pre>  two\nlines</pre>") == kind(Kind::Verse) + "\xC2\xA0\xC2\xA0two\x0Blines\n");
    CHECK(flatten_one("<p>a</p><hr/><p>b</p>") == plain + "a\n" + kind(Kind::Rule) + "\n" + plain + "b\n");
    // Hidden things: scripts, page numbers from print, display:none.
    CHECK(flatten_one("<p>a<script>x()</script><span class=\"pageNum\">[12]</span><span style=\"display: none\">h"
                      "</span>b</p>") == plain + "ab\n");
    CHECK(flatten_one("<ul><li>one</li><li>two</li></ul>") == kind(Kind::Item) + "one\n" + kind(Kind::Item) + "two\n");
    CHECK(flatten_one("<blockquote><p>q</p></blockquote>") == kind(Kind::Quote) + "q\n");
    CHECK(flatten_one("<p class=\"center\">c</p>") == kind(Kind::Centered) + "c\n");
    CHECK(flatten_one("<p style=\"font-style: italic\">s</p>") == plain + "\x01s\x02\n");
    CHECK(flatten_one("<table><tr><td>x</td><td>y</td></tr></table>") == plain + "x y\n");
    CHECK(flatten_one("<p>a&nbsp;b &mdash; c\xEF\xBB\xBF</p>") == plain + "a\xC2\xA0" "b \xE2\x80\x94 c\n");
    // Unclosed and stray tags don't confuse it.
    CHECK(flatten_one("<p><b>bold<p>next</p></i></p>") ==
          plain + "\x03" "bold\x04\n" + "\x03next\x04\n");

    // Headings are noted, for books without contents.
    books::StringSink out;
    books::Flattener flattener(out);
    flattener.begin_document();
    books::XmlParser parser(flattener);
    const std::string doc = "<p>x</p><h1>The <i>First</i>\nOne</h1>";
    parser.feed(doc.data(), doc.size());
    parser.finish();
    flattener.end_document();
    CHECK(flattener.headings().size() == 1 && flattener.headings()[0].title == "The First One" &&
          flattener.headings()[0].offset == plain.size() + 2);
}

void test_prepare_epub()
{
    const std::string epub = small_epub();
    books::MemorySource source(epub);
    books::Inflater inflater;
    books::StringSink text;
    books::BookMeta meta;
    CHECK(books::prepare_epub(source, inflater, text, meta) == books::PrepareResult::Ok);
    CHECK(meta.title == "A Small Book" && meta.author == "Ann Author");
    CHECK(meta.text_size == text.bytes.size());
    CHECK(meta.source_size == epub.size());
    // Contents entries land on their headings; the missing id on its document's start.
    CHECK(meta.chapters.size() == 4);
    if (meta.chapters.size() == 4) {
        CHECK(text.bytes.compare(meta.chapters[0].offset, 12, kind(Kind::Heading) + "Chapter One") == 0);
        CHECK(text.bytes.compare(meta.chapters[1].offset, 7, kind(Kind::Heading) + "A Part") == 0);
        CHECK(meta.chapters[1].depth == 1);
        CHECK(text.bytes.compare(meta.chapters[2].offset, 12, kind(Kind::Heading) + "Chapter Two") == 0);
        CHECK(meta.chapters[3].offset == meta.chapters[2].offset);  // "Lost": its document's start
    }
    // A new page for each document and for "A Part" (far from the last break);
    // the notes left the reading order.
    const std::string page_break = kind(Kind::PageBreak) + "\n";
    size_t breaks = 0;
    for (size_t at = text.bytes.find(page_break); at != std::string::npos; at = text.bytes.find(page_break, at + 1)) {
        ++breaks;
    }
    CHECK(breaks == 2);
    CHECK(text.bytes.find("Notes") == std::string::npos);
    CHECK(text.bytes.find("Ignored") == std::string::npos);
    CHECK(text.bytes.find("red") == std::string::npos);
    CHECK(text.bytes.find("night\xE2\x80\x94the rain fell & fell.") != std::string::npos);

    const std::string locked = small_epub(true);
    books::MemorySource locked_source(locked);
    CHECK(books::prepare_epub(locked_source, inflater, text, meta) == books::PrepareResult::Locked);
    books::MemorySource junk("not a book");
    CHECK(books::prepare_epub(junk, inflater, text, meta) == books::PrepareResult::NotABook);
}

void test_txt()
{
    std::string book = "\xEF\xBB\xBFTitle: The Test\r\nAuthor: Some Body\r\n\r\n";
    const std::string line = "This line is wrapped by hand, the way old etexts were made, ok.";  // 63 characters
    for (int chapter = 1; chapter <= 3; ++chapter) {
        book += "\r\n\r\nCHAPTER " + std::string(chapter == 1 ? "I" : chapter == 2 ? "II" : "III") + ".\r\n\r\n";
        for (int p = 0; p < 3; ++p) {
            for (int l = 0; l < 4; ++l) {
                book += line + "\r\n";
            }
            book += "\r\n";
        }
    }
    books::MemorySource source(book);
    books::StringSink text;
    books::BookMeta meta;
    CHECK(books::prepare_txt(source, text, meta) == books::PrepareResult::Ok);
    CHECK(meta.title == "The Test" && meta.author == "Some Body");
    CHECK(meta.chapters.size() == 3);
    if (meta.chapters.size() == 3) {
        CHECK(meta.chapters[1].title == "CHAPTER II.");
        CHECK(text.bytes.compare(meta.chapters[1].offset, 12, kind(Kind::Heading) + "CHAPTER II.") == 0);
    }
    // Lines join into paragraphs; no carriage returns or byte-order marks survive.
    CHECK(text.bytes.find(line + " " + line) != std::string::npos);
    CHECK(text.bytes.find('\r') == std::string::npos);
    CHECK(text.bytes.find("\xEF\xBB\xBF") == std::string::npos);

    // Windows-1252 becomes UTF-8; short lines stay lines.
    const std::string cp1252 = "\x93Quoted\x94 \x97 caf\xE9\nSecond line\n";
    books::MemorySource cp_source(cp1252);
    text.bytes.clear();
    CHECK(books::prepare_txt(cp_source, text, meta) == books::PrepareResult::Ok);
    CHECK(text.bytes == kind(Kind::Plain) + "\xE2\x80\x9CQuoted\xE2\x80\x9D \xE2\x80\x94 caf\xC3\xA9\nSecond line\n");
    CHECK(meta.title.empty());
}

void test_layout()
{
    const std::string t = sample_text();
    books::MemorySource source(t);
    for (int size = 0; size < pip::ui::kReaderSizes; ++size) {
        const books::PageSpec spec = pip::ui::reader_spec(size);
        books::Layout layout(spec);
        books::TextWindow window(source, 32 * 1024);
        const std::vector<books::Cursor> pages = books::paginate(window, layout);
        CHECK(pages.size() > 6);
        std::string seen;
        int lines = 0;
        int flush_right = 0;
        bool bounds_ok = true;
        for (size_t i = 0; i < pages.size(); ++i) {
            books::Page page;
            const books::Cursor next = layout.page(window, pages[i], &page);
            CHECK(i + 1 == pages.size() ? next.offset == t.size() && page.last : next == pages[i + 1]);
            seen += page_visible(page);
            // Every run within the margins; count lines that reach the right one.
            int last_baseline = -1;
            int line_right = 0;
            for (const auto &run : page.runs) {
                const int w = pip::gfx::text_width(layout.font(run.font), page.chars.c_str() + run.text);
                if (run.x < spec.margin_x || run.x + w > spec.width - spec.margin_x + 1 ||
                    run.baseline > spec.height - spec.margin_bottom || run.baseline < spec.margin_top) {
                    bounds_ok = false;
                }
                if (run.baseline != last_baseline) {
                    if (last_baseline >= 0) {
                        ++lines;
                        flush_right += line_right == spec.width - spec.margin_x ? 1 : 0;
                    }
                    last_baseline = run.baseline;
                }
                line_right = run.x + w;
            }
            CHECK(books::page_of(pages, pages[i].offset) == i);
        }
        CHECK(bounds_ok);
        // Nothing lost, nothing twice, all in order.
        CHECK(seen == visible(t));
        // Justified body text: most lines end exactly at the margin.
        CHECK(lines > 0 && flush_right * 10 > lines * 6);
    }
}

void test_layout_details()
{
    const books::PageSpec spec = pip::ui::reader_spec(1);
    books::Layout layout(spec);
    // A soft hyphen breaks a word that won't fit, drawn as "-".
    std::string word = "extra\xC2\xAD" "ordinarily";
    std::string t;
    for (int i = 0; i < 60; ++i) {
        t += word + " ";
    }
    t += "\n";
    books::MemorySource source(t);
    books::TextWindow window(source, 32 * 1024);
    books::Page page;
    layout.page(window, {0, 0}, &page);
    bool hyphen = false;
    for (const auto &run : page.runs) {
        hyphen |= std::strcmp(page.chars.c_str() + run.text, "-") == 0;
        CHECK(std::strstr(page.chars.c_str() + run.text, "\xC2\xAD") == nullptr);  // never drawn
    }
    CHECK(hyphen);

    // Items get a bullet; page breaks start pages; a page that starts mid-paragraph in italics stays italic.
    const std::string items = kind(Kind::Item) + "First item\n" + kind(Kind::PageBreak) + "\n" +
                              kind(Kind::Item) + "Second item\n";
    books::MemorySource item_source(items);
    books::TextWindow item_window(item_source, 32 * 1024);
    const std::vector<books::Cursor> item_pages = books::paginate(item_window, layout);
    CHECK(item_pages.size() == 2);
    layout.page(item_window, item_pages[0], &page);
    CHECK(!page.runs.empty() && std::strcmp(page.chars.c_str() + page.runs[0].text, "\xE2\x80\xA2") == 0);

    std::string italic = "\x01";
    for (int i = 0; i < 800; ++i) {
        italic += "word" + std::to_string(i) + " ";
    }
    italic += "\x02\n";
    books::MemorySource italic_source(italic);
    books::TextWindow italic_window(italic_source, 32 * 1024);
    const std::vector<books::Cursor> italic_pages = books::paginate(italic_window, layout);
    CHECK(italic_pages.size() >= 2);
    if (italic_pages.size() >= 2) {
        CHECK((italic_pages[1].state & 0x40) != 0);  // mid-paragraph
        layout.page(italic_window, italic_pages[1], &page);
        CHECK(!page.runs.empty() && page.runs[0].font == books::Page::Italic);
        CHECK(page.runs.empty() || page.runs[0].x == spec.margin_x);  // no indent mid-paragraph
    }

    // The index file, and the meta file.
    const std::string bytes = books::index_to_bytes(italic_pages, layout.key(), static_cast<uint32_t>(italic.size()));
    std::vector<books::Cursor> back;
    CHECK(books::index_from_bytes(bytes, layout.key(), static_cast<uint32_t>(italic.size()), back) &&
          back == italic_pages);
    CHECK(!books::index_from_bytes(bytes, layout.key() + 1, static_cast<uint32_t>(italic.size()), back));
    CHECK(!books::index_from_bytes(bytes, layout.key(), static_cast<uint32_t>(italic.size()) + 1, back));
    std::string broken = bytes;
    broken[broken.size() - 3] = '\x7F';
    CHECK(!books::index_from_bytes(broken.substr(0, broken.size() - 1), layout.key(),
                                   static_cast<uint32_t>(italic.size()), back));
    CHECK(books::Layout(pip::ui::reader_spec(0)).key() != layout.key());

    books::BookMeta meta;
    meta.title = "T \"quoted\"";
    meta.author = "A";
    meta.text_size = 1000;
    meta.source_size = 5000;
    meta.chapters = {{"One", 0, 0}, {"Two \xE2\x80\x94 more", 500, 1}};
    books::BookMeta read;
    CHECK(books::meta_from_json(books::meta_to_json(meta), read));
    CHECK(read.title == meta.title && read.text_size == 1000 && read.source_size == 5000 &&
          read.chapters.size() == 2 && read.chapters[1].title == meta.chapters[1].title &&
          read.chapters[1].offset == 500 && read.chapters[1].depth == 1);
    CHECK(books::chapter_at(meta.chapters, 0) == 0 && books::chapter_at(meta.chapters, 499) == 0 &&
          books::chapter_at(meta.chapters, 700) == 1);
    CHECK(!books::meta_from_json("{\"v\":99,\"text\":5}", read));
    CHECK(books::book_id("Moby.epub", 1000) == books::book_id("Moby.epub", 1000));
    CHECK(books::book_id("Moby.epub", 1000) != books::book_id("Moby.epub", 1001));
    CHECK(books::book_id("Moby.epub", 1000).size() == 16);

    // Names for books sent from the phone page.
    CHECK(books::upload_name("pg2701-images-3.epub") == "pg2701-images-3.epub");
    CHECK(books::upload_name("Moby Dick.EPUB") == "Moby Dick.epub");
    CHECK(books::upload_name("notes.Txt") == "notes.txt");
    CHECK(books::upload_name("C:\\Users\\me\\Books\\Emma.epub") == "Emma.epub");
    CHECK(books::upload_name("../../pip/cache/x.epub") == "x.epub");
    CHECK(books::upload_name("a:b*c?\"d\"<e>|f.epub") == "a_b_c__d__e__f.epub");
    CHECK(books::upload_name("tab\there\x7F.txt") == "tab_here_.txt");
    CHECK(books::upload_name("..hidden .epub") == "hidden.epub");
    CHECK(books::upload_name(" . .epub") == "book.epub");
    CHECK(books::upload_name(".epub") == "book.epub");
    CHECK(books::upload_name("Les Mis\xC3\xA9rables \xE2\x80\x94 I.epub") == "Les Mis\xC3\xA9rables \xE2\x80\x94 I.epub");
    CHECK(books::upload_name("bad\xC3(\xE0\x80\x80\xED\xA0\x80.epub") == "bad_(______.epub");
    CHECK(books::upload_name("book.pdf").empty());
    CHECK(books::upload_name("book.epub.zip").empty());
    CHECK(books::upload_name("epub").empty());
    CHECK(books::upload_name("").empty());
    {
        std::string long_name(150, 'x');
        CHECK(books::upload_name(long_name + ".epub") == std::string(books::kMaxUploadStem, 'x') + ".epub");
        // A long name cut between whole characters only (é is two bytes).
        std::string accents;
        for (int i = 0; i < 60; ++i) {
            accents += "\xC3\xA9";
        }
        const std::string cut = books::upload_name(accents + ".txt");
        CHECK(cut == accents.substr(0, books::kMaxUploadStem) + ".txt");
        // Trailing dots and spaces left by the cut go too.
        const std::string spaced = books::upload_name(std::string(99, 'y') + "  zz.epub");
        CHECK(spaced == std::string(99, 'y') + ".epub");
    }
}

// A card that fails: reads from `bad_from` on give nothing while it's broken.
class FlakySource : public books::Source {
public:
    explicit FlakySource(const std::string &bytes) : bytes_(bytes) {}
    uint32_t size() const override { return bytes_.size(); }
    size_t read(uint32_t offset, void *out, size_t len) override
    {
        if (failures != 0 && offset + len > bad_from) {
            failures -= failures > 0 ? 1 : 0;
            return 0;
        }
        return bytes_.read(offset, out, len);
    }
    uint32_t bad_from = 0;
    int failures = 0;  // -1: every read there

private:
    books::MemorySource bytes_;
};

void test_card_error_while_laying_out()
{
    std::string t;
    while (t.size() < 200 * 1024) {
        t += sample_text();
    }
    const books::Layout layout(pip::ui::reader_spec(1));
    FlakySource source(t);
    books::TextWindow window(source, 32 * 1024);
    const std::vector<books::Cursor> good = books::paginate(window, layout);
    CHECK(!window.take_failed() && books::reaches_end(window, layout, good));
    CHECK(!books::reaches_end(window, layout, {}));

    // The card goes halfway through: the list is short, and says so.
    source.bad_from = static_cast<uint32_t>(t.size() / 2);
    source.failures = -1;
    books::TextWindow broken(source, 32 * 1024);
    const std::vector<books::Cursor> cut = books::paginate(broken, layout);
    CHECK(cut.size() < good.size() && broken.take_failed() && !broken.take_failed());
    CHECK(!books::reaches_end(broken, layout, cut));
    // A short list kept by an older Pip is noticed once the card reads again,
    // even one that ends on a real page.
    source.failures = 0;
    books::TextWindow healed(source, 32 * 1024);
    CHECK(!books::reaches_end(healed, layout, cut));
    CHECK(!books::reaches_end(healed, layout, {good.begin(), good.end() - 1}));
    CHECK(books::reaches_end(healed, layout, good) && !healed.take_failed());

    // One read that fails and then works: whatever came of it isn't kept.
    source.failures = 1;
    books::TextWindow once(source, 32 * 1024);
    books::paginate(once, layout);
    CHECK(once.take_failed());
}

void test_open_book()
{
    const std::string t = sample_text();
    books::MemorySource source(t);
    books::BookMeta meta;
    meta.text_size = static_cast<uint32_t>(t.size());
    books::OpenBook book(source, meta, pip::ui::reader_spec(1));
    book.set_pages(books::paginate(book.window(), book.layout()));
    const int count = book.page_count();
    book.go_to_page(count / 2);
    const uint32_t middle = book.offset();
    // Changing sizes back and forth comes back to the same page.
    for (int size : {3, 0, 2, 1}) {
        book.set_spec(pip::ui::reader_spec(size));
        book.set_pages(books::paginate(book.window(), book.layout()));
    }
    CHECK(book.page_count() == count && book.offset() == middle);
    book.go_to_page(-5);
    CHECK(book.page() == 0);
    book.go_to_page(count + 10);
    CHECK(book.page() == count - 1);
    book.go_to_offset(middle + 1);
    CHECK(book.offset() == middle);
    CHECK(!book.current().runs.empty());
}

void test_places()
{
    books::ReaderState state;
    const std::string a = books::book_id("a.epub", 1);
    books::remember(state, a, 500, 1001);
    CHECK(books::percent_read(state, a) == 50);
    CHECK(books::percent_read(state, books::book_id("b.epub", 1)) == -1);
    CHECK(state.last == a);
    books::remember(state, "not an id", 1, 2);
    CHECK(state.places.size() == 1);
    for (int i = 0; i < 70; ++i) {
        books::remember(state, books::book_id("book" + std::to_string(i), 1), 0, 10);
    }
    CHECK(state.places.size() == books::ReaderState::kMaxPlaces);
    CHECK(books::find_place(state, a) == nullptr);  // the longest-unopened went
    state.size = 3;
    state.clockwise = false;
    state.seq = 7;
    books::ReaderState read;
    CHECK(books::from_json(books::to_json(state), read));
    CHECK(read.size == 3 && !read.clockwise && read.seq == 7 && read.last == state.last &&
          read.places.size() == state.places.size() && read.clock == state.clock);
    books::ReaderState older = state;
    older.seq = 6;
    older.size = 0;
    books::ReaderState loaded;
    CHECK(books::load_newest({books::to_json(older), "", books::to_json(state)}, loaded) == 2 && loaded.size == 3);
    CHECK(books::load_newest({"garbage", ""}, loaded) == -1);

    // The last book's title goes with it: kept for the same book, dropped for
    // another, and optional in older files.
    const std::string b = books::book_id("another book", 7);
    books::ReaderState titled;
    books::remember(titled, a, 500, 1001);
    titled.last_title = "Moby Dick; Or, The Whale";
    books::remember(titled, a, 600, 1001);
    CHECK(titled.last_title == "Moby Dick; Or, The Whale");
    books::ReaderState back;
    CHECK(books::from_json(books::to_json(titled), back) && back.last == a && back.last_title == titled.last_title);
    books::remember(titled, b, 0, 10);
    CHECK(titled.last == b && titled.last_title.empty());
    back.last_title = "old";
    CHECK(books::from_json(books::to_json(titled), back) && back.last_title.empty());
    titled.last_title = std::string(600, 'x');  // too long to keep
    CHECK(books::from_json(books::to_json(titled), back) && back.last == b && back.last_title.empty());
}

// Bookmarks, kept with each book's place in reader.json.
void test_bookmarks()
{
    books::ReaderState state;
    const std::string a = books::book_id("a.epub", 1);
    const std::string b = books::book_id("b.epub", 1);
    // A book needs a place first.
    books::set_marks(state, a, {5});
    CHECK(books::marks_of(state, a).empty() && books::marks_room(state, a) == 0);
    books::remember(state, a, 0, 1000);
    CHECK(books::marks_room(state, a) == books::ReaderState::kMaxMarks);
    // Sorted, without duplicates or offsets past the text.
    books::set_marks(state, a, {700, 20, 700, 1000, 5000, 0});
    CHECK((books::marks_of(state, a) == std::vector<uint32_t>{0, 20, 700}));
    CHECK(books::marks_room(state, a) == books::ReaderState::kMaxMarks - 3);
    // At most kMaxMarks in one book.
    std::vector<uint32_t> many;
    for (uint32_t i = 0; i < 80; ++i) {
        many.push_back(i * 10);
    }
    books::set_marks(state, a, many);
    CHECK(books::marks_of(state, a).size() == books::ReaderState::kMaxMarks && books::marks_room(state, a) == 0);
    // Remembering the place again keeps them.
    books::remember(state, a, 300, 1000);
    CHECK(books::marks_of(state, a).size() == books::ReaderState::kMaxMarks);

    // In and out of reader.json; a place without any has no fifth item.
    books::remember(state, b, 10, 2000);
    books::ReaderState read;
    const std::string json = books::to_json(state);
    CHECK(books::from_json(json, read));
    CHECK(books::marks_of(read, a) == books::marks_of(state, a) && books::marks_of(read, b).empty());
    CHECK(json.find("\"" + b + "\",10,2000," + std::to_string(state.places.back().opened) + "]") != std::string::npos);
    // Older firmware's places (four items) load without bookmarks; a damaged
    // list keeps only what makes sense.
    const std::string old = "{\"v\":1,\"seq\":2,\"places\":[[\"" + a + "\",5,1000,1]]}";
    CHECK(books::from_json(old, read) && read.places.size() == 1 && read.places[0].marks.empty());
    const std::string odd = "{\"v\":1,\"seq\":2,\"places\":[[\"" + a + "\",5,1000,1,[9,\"x\",-3,3,9,4000]]]}";
    CHECK(books::from_json(odd, read) && (read.places[0].marks == std::vector<uint32_t>{3, 9}));

    // At most kMaxAllMarks in all books: seven books of 50 fill it at the sixth.
    books::ReaderState full;
    std::vector<std::string> ids;
    for (int i = 0; i < 7; ++i) {
        ids.push_back(books::book_id("full" + std::to_string(i), 1));
        books::remember(full, ids.back(), 0, 100000);
        books::set_marks(full, ids.back(), many);
    }
    size_t total = 0;
    for (const std::string &id : ids) {
        total += books::marks_of(full, id).size();
    }
    CHECK(total == books::ReaderState::kMaxAllMarks && books::marks_of(full, ids[6]).empty());
    CHECK(books::marks_room(full, ids[6]) == 0 && books::marks_room(full, ids[0]) == 0);
    // Removing some in one book makes room in another.
    books::set_marks(full, ids[0], {1, 2});
    CHECK(books::marks_room(full, ids[6]) == books::ReaderState::kMaxMarks - 2);
    // A file over the total keeps what fits.
    std::string big = "{\"v\":1,\"seq\":2,\"places\":[";
    for (int i = 0; i < 8; ++i) {
        big += std::string(i > 0 ? "," : "") + "[\"" + books::book_id("big" + std::to_string(i), 1) + "\",0,100000," +
               std::to_string(i) + ",[";
        for (int m = 0; m < 50; ++m) {
            big += std::string(m > 0 ? "," : "") + std::to_string(m * 7);
        }
        big += "]]";
    }
    big += "]}";
    CHECK(books::from_json(big, read));
    size_t loaded_total = 0;
    for (const books::Place &place : read.places) {
        loaded_total += place.marks.size();
    }
    CHECK(read.places.size() == 8 && loaded_total == books::ReaderState::kMaxAllMarks);
}

void test_quarter_turn_and_refresh()
{
    std::vector<uint8_t> portrait_bytes(pip::gfx::kGrayFrameBytes);
    std::vector<uint8_t> screen_bytes(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas portrait(480, 800, portrait_bytes.data());
    pip::gfx::Canvas screen(800, 480, screen_bytes.data());
    portrait.clear(pip::gfx::Gray::White);
    portrait.set_pixel(0, 0, pip::gfx::Gray::Black);    // the page's top left
    portrait.set_pixel(479, 0, pip::gfx::Gray::Dark);   // top right
    portrait.set_pixel(10, 700, pip::gfx::Gray::Light);
    screen.draw_quarter_turned(portrait, true);
    // Clockwise: the page's top runs down the screen's left edge.
    CHECK(screen.pixel(0, 479) == pip::gfx::Gray::Black);
    CHECK(screen.pixel(0, 0) == pip::gfx::Gray::Dark);
    CHECK(screen.pixel(700, 469) == pip::gfx::Gray::Light);
    screen.draw_quarter_turned(portrait, false);
    CHECK(screen.pixel(799, 0) == pip::gfx::Gray::Black);
    CHECK(screen.pixel(799, 479) == pip::gfx::Gray::Dark);
    CHECK(screen.pixel(99, 10) == pip::gfx::Gray::Light);

    // Page turns: partial, with every sixth a full refresh, and no flash after.
    pip::ui::RefreshPolicy policy;
    CHECK(policy.choose(pip::ui::RefreshHint::Page) == pip::ui::PanelMode::MonoFull);  // the first frame
    int full = 0;
    for (int i = 0; i < 12; ++i) {
        full += policy.choose(pip::ui::RefreshHint::Turn) == pip::ui::PanelMode::MonoFull ? 1 : 0;
        CHECK(!policy.cleanup_due());
    }
    CHECK(full == 2);
}

// The Reader in the shell: the tile, the request for the library, a book's page
// turned onto the screen, its tap zones, buttons and swipes, and the menu.
void test_reader_screen()
{
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.attach_reader();
    std::vector<uint8_t> bytes(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas canvas(800, 480, bytes.data());
    const auto tap = [&](int x, int y) {
        pip::input::Event e;
        e.kind = pip::input::Kind::Tap;
        e.x = x;
        e.y = y;
        shell.handle(e, 1000);
        shell.render(canvas);
    };
    const auto press = [&](pip::input::Button button, pip::input::Kind kind = pip::input::Kind::ButtonClick) {
        pip::input::Event e;
        e.kind = kind;
        e.button = button;
        shell.handle(e, 1000);
    };

    shell.render(canvas);
    // Tools, then the Reader tile.
    const int tools = shell.targets().index_of(pip::ui::kTargetTabBase + 1);
    CHECK(tools >= 0);
    const pip::gfx::Rect tab = shell.targets().at(tools).rect;
    tap(tab.x + tab.w / 2, tab.y + tab.h / 2);
    const int tile = shell.targets().index_of(pip::ui::kTargetToolBase + pip::ui::kToolReader);
    CHECK(tile >= 0);
    const pip::gfx::Rect r = shell.targets().at(tile).rect;
    tap(r.x + r.w / 2, r.y + r.h / 2);
    CHECK(shell.reader_open());
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Library);

    // What the device does: the shelf, then a book opened.
    pip::ui::ReaderScreen &reader = *shell.reader();
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, {{"a.epub", "A Book", "Someone", 12, false, {}}});
    shell.reader_updated();
    shell.render(canvas);
    const int row = shell.targets().index_of(pip::ui::kTargetLibraryRow);
    CHECK(row >= 0);
    const pip::gfx::Rect row_rect = shell.targets().at(row).rect;
    tap(row_rect.x + 20, row_rect.y + 20);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Open);
    CHECK(reader.chosen() != nullptr && reader.chosen()->file == "a.epub");

    const std::string t = sample_text();
    books::MemorySource source(t);
    books::BookMeta meta;
    meta.title = "A Book";
    meta.text_size = static_cast<uint32_t>(t.size());
    meta.chapters = {{"Chapter 1", 0, 0}, {"Chapter 2", static_cast<uint32_t>(t.find("Chapter 2") - 1), 0}};
    books::OpenBook book(source, meta, pip::ui::reader_spec(reader.text_size()));
    book.set_pages(books::paginate(book.window(), book.layout()));
    reader.opened(&book);
    shell.reader_updated();
    shell.render(canvas);
    CHECK(reader.on_page() && shell.reading());

    // Clockwise, the page's (x, y) is the screen's (y, 479 - x): its right side is the screen's top.
    tap(400, 479 - 400);  // the page's right side, low down
    CHECK(book.page() == 1);
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);  // render() took it
    tap(400, 479 - 40);  // its left side
    CHECK(book.page() == 0);
    press(pip::input::Button::Down);
    CHECK(book.page() == 1 && shell.pending_hint() == pip::ui::RefreshHint::Turn);
    press(pip::input::Button::Up);
    CHECK(book.page() == 0);
    // A swipe towards the page's left (down the screen, held clockwise) turns forward.
    pip::input::Event swipe;
    swipe.kind = pip::input::Kind::SwipeDown;
    shell.handle(swipe, 1000);
    CHECK(book.page() == 1);
    swipe.kind = pip::input::Kind::SwipeLeft;  // along the page: nothing, and no tab change
    shell.handle(swipe, 1000);
    CHECK(book.page() == 1 && shell.reader_open());
    // Holding Down records nothing here.
    press(pip::input::Button::Down, pip::input::Kind::ButtonLong);
    CHECK(shell.take_voice_request() == pip::ui::Shell::VoiceRequest::None);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::None);
    CHECK(reader.take_moved());

    // The top opens the menu; A+ asks for a new layout.
    shell.render(canvas);
    tap(40, 479 - 240);
    CHECK(!reader.on_page());
    shell.render(canvas);
    const int larger = shell.targets().index_of(pip::ui::kTargetReaderLarger);
    CHECK(larger >= 0);
    const pip::gfx::Rect larger_rect = shell.targets().at(larger).rect;
    tap(larger_rect.x + larger_rect.w / 2, larger_rect.y + larger_rect.h / 2);
    CHECK(reader.text_size() == pip::ui::kReaderDefaultSize + 1);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Relayout);
    // Turning the screen around: then a tap on the page's right is on the screen's other side.
    const int turn = shell.targets().index_of(pip::ui::kTargetReaderTurn);
    CHECK(turn >= 0);
    const pip::gfx::Rect turn_rect = shell.targets().at(turn).rect;
    tap(turn_rect.x + turn_rect.w / 2, turn_rect.y + turn_rect.h / 2);
    CHECK(!reader.clockwise());
    const int resume = shell.targets().index_of(pip::ui::kTargetReaderResume);
    CHECK(resume >= 0);
    const pip::gfx::Rect resume_rect = shell.targets().at(resume).rect;
    tap(resume_rect.x + resume_rect.w / 2, resume_rect.y + resume_rect.h / 2);
    CHECK(reader.on_page());
    const int before = book.page();
    tap(799 - 400, 400);  // counter-clockwise, the page's (x, y) is the screen's (799 - y, x)
    CHECK(book.page() == before + 1);
    // The chapters, from the menu.
    press(pip::input::Button::Ok);
    shell.render(canvas);
    const int chapters = shell.targets().index_of(pip::ui::kTargetReaderChapters);
    CHECK(chapters >= 0);
    const pip::gfx::Rect chapters_rect = shell.targets().at(chapters).rect;
    tap(chapters_rect.x + chapters_rect.w / 2, chapters_rect.y + chapters_rect.h / 2);
    const int second = shell.targets().index_of(pip::ui::kTargetChapterRow + 1);
    CHECK(second >= 0);
    const pip::gfx::Rect second_rect = shell.targets().at(second).rect;
    tap(second_rect.x + second_rect.w / 2, second_rect.y + second_rect.h / 2);
    CHECK(reader.on_page() && book.chapter() == 1);
    // Holding Up: back to the library, which asks to close the book.
    press(pip::input::Button::Up, pip::input::Kind::ButtonLong);
    CHECK(!reader.on_page() && shell.reader_open());
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Close);
    reader.closed();
    press(pip::input::Button::Up, pip::input::Kind::ButtonLong);
    CHECK(!shell.reader_open());

    // The Reader tile always opens on the library, never straight into the
    // book read last.
    shell.render(canvas);
    const int again = shell.targets().index_of(pip::ui::kTargetToolBase + pip::ui::kToolReader);
    CHECK(again >= 0);
    const pip::gfx::Rect again_rect = shell.targets().at(again).rect;
    tap(again_rect.x + again_rect.w / 2, again_rect.y + again_rect.h / 2);
    CHECK(shell.reader_open() && !reader.full_screen());
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Library);
    // Nor to a book still open: the library all the same, and the device
    // closes the book.
    reader.opened(&book);
    CHECK(reader.on_page());
    reader.reset();
    CHECK(!reader.full_screen() && shell.take_reader_request() == pip::ui::ReaderScreen::Request::Library);
    reader.closed();
}

// Pip held upright (plan §3.16): the library in portrait, and the book's
// views drawn straight onto the frame, with taps and swipes in the page's
// own terms.
void test_reader_portrait()
{
    using pip::gfx::Turn;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.attach_reader();
    pip::state::ScreenPrefs prefs;
    prefs.portrait = true;
    shell.set_screen(prefs);
    std::vector<uint8_t> bytes(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas canvas(800, 480, bytes.data());
    Turn shown = shell.render(canvas);
    // A tap on the frame's (x, y), sent as the landscape touch screen reports it.
    const auto tap = [&](int x, int y) {
        pip::input::Event e;
        e.kind = pip::input::Kind::Tap;
        e.x = shown == Turn::PortraitCounter ? 799 - y : y;
        e.y = shown == Turn::PortraitCounter ? x : 479 - x;
        shell.handle(e, 1000);
        shown = shell.render(canvas);
    };
    const auto tap_target = [&](int id) {
        const int index = shell.targets().index_of(id);
        CHECK(index >= 0);
        if (index >= 0) {
            const pip::gfx::Rect r = shell.targets().at(index).rect;
            tap(r.x + r.w / 2, r.y + r.h / 2);
        }
    };
    const auto apart = [&]() {
        for (int i = 0; i < shell.targets().size(); ++i) {
            const pip::gfx::Rect a = shell.targets().at(i).rect;
            if (a.x < 0 || a.y < 0 || a.right() > canvas.width() || a.bottom() > canvas.height()) {
                return false;
            }
            for (int j = i + 1; j < shell.targets().size(); ++j) {
                if (!a.intersect(shell.targets().at(j).rect).empty()) {
                    return false;
                }
            }
        }
        return true;
    };

    CHECK(shown == Turn::PortraitClockwise && canvas.width() == 480);
    tap_target(pip::ui::kTargetTabBase + 1);
    tap_target(pip::ui::kTargetToolBase + pip::ui::kToolReader);
    CHECK(shell.reader_open() && shown == Turn::PortraitClockwise);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Library);

    // Twelve books: seven rows a page with their covers (landscape four), ↑
    // and ↓ in a footer row.
    pip::ui::ReaderScreen &reader = *shell.reader();
    std::vector<pip::ui::LibraryEntry> shelf;
    for (int i = 0; i < 12; ++i) {
        shelf.push_back({"b" + std::to_string(i) + ".epub", "Book " + std::to_string(i), "Someone", -1, false, {}});
    }
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, shelf);
    shell.reader_updated();
    shown = shell.render(canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetLibraryRow + 6) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetLibraryRow + 7) < 0);
    CHECK(reader.library_first() == 0 && reader.library_rows() == 7);
    CHECK(shell.targets().index_of(pip::ui::kTargetLibraryDown) >= 0 && apart());
    tap_target(pip::ui::kTargetLibraryDown);
    CHECK(reader.library_first() == 7);
    tap_target(pip::ui::kTargetLibraryRow + 1);  // the ninth book
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Open);
    CHECK(reader.chosen() != nullptr && reader.chosen()->file == "b8.epub");

    // Getting ready: Pip's message, upright.
    reader.set_busy("Getting ready...", "Turning it into pages.");
    shell.reader_updated();
    CHECK(shell.render(canvas) == Turn::PortraitClockwise && canvas.width() == 480);

    const std::string t = sample_text();
    books::MemorySource source(t);
    books::BookMeta meta;
    meta.title = "A Book";
    meta.text_size = static_cast<uint32_t>(t.size());
    meta.chapters = {{"Chapter 1", 0, 0}, {"Chapter 2", static_cast<uint32_t>(t.find("Chapter 2") - 1), 0}};
    books::OpenBook book(source, meta, pip::ui::reader_spec(reader.text_size()));
    book.set_pages(books::paginate(book.window(), book.layout()));
    reader.opened(&book);
    shell.reader_updated();
    shown = shell.render(canvas);
    CHECK(reader.on_page() && shown == Turn::PortraitClockwise);
    // The page's targets are in its own terms: no turning.
    const int menu = shell.targets().index_of(pip::ui::kTargetReaderMenu);
    CHECK(menu >= 0 && shell.targets().at(menu).rect.w == 480 && shell.targets().at(menu).rect.y == 0);
    // The page itself is drawn straight onto the frame: its text is near the top.
    bool ink_near_top = false;
    for (int y = 20; y < 80 && !ink_near_top; ++y) {
        for (int x = 0; x < 480 && !ink_near_top; ++x) {
            ink_near_top = canvas.pixel(x, y) == pip::gfx::Gray::Black;
        }
    }
    CHECK(ink_near_top);

    tap(400, 400);  // the page's right side
    CHECK(book.page() == 1);
    tap(40, 400);  // its left side
    CHECK(book.page() == 0);
    // A swipe right to left across the page turns forward; on the landscape
    // touch screen, held clockwise, that's a swipe down.
    pip::input::Event swipe;
    swipe.kind = pip::input::Kind::SwipeDown;
    shell.handle(swipe, 1000);
    CHECK(book.page() == 1);
    swipe.kind = pip::input::Kind::SwipeUp;
    shell.handle(swipe, 1000);
    CHECK(book.page() == 0);
    shown = shell.render(canvas);

    // The menu, upright, then turning around: the whole screen follows.
    tap(240, 40);
    CHECK(!reader.on_page() && apart());
    // Its cover for the sleep screen: chosen, then said instead of offered.
    CHECK(shell.screen().sleep == pip::state::SleepShow::Pip);
    tap_target(pip::ui::kTargetReaderSleepCover);
    CHECK(shell.screen().sleep == pip::state::SleepShow::Book && shell.take_screen_changed());
    CHECK(!reader.on_page() && shell.targets().index_of(pip::ui::kTargetReaderSleepCover) < 0 && apart());
    tap_target(pip::ui::kTargetReaderTurn);
    CHECK(!reader.clockwise() && shell.screen().turned && shown == Turn::PortraitCounter);
    CHECK(shell.take_screen_changed());
    tap_target(pip::ui::kTargetReaderResume);
    CHECK(reader.on_page());
    tap(400, 400);  // the page's right, now held the other way
    CHECK(book.page() == 1);
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderChapters);
    CHECK(apart());
    tap_target(pip::ui::kTargetChapterRow + 1);
    CHECK(reader.on_page() && book.chapter() == 1);

    // Bookmarks. None yet: the list only says how to add one.
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderMarks);
    CHECK(apart() && shell.targets().index_of(pip::ui::kTargetMarkRow) < 0);
    tap_target(pip::ui::kTargetMarkBack);
    // Mark page: back on the page, with the ribbon; the caller hears once.
    const int marked_page = book.page();
    const uint32_t marked_at = book.offset();
    tap_target(pip::ui::kTargetReaderMark);
    CHECK(reader.on_page() && reader.page_marked() && reader.take_marks_changed() && !reader.take_marks_changed());
    CHECK((reader.marks() == std::vector<uint32_t>{marked_at}));
    tap(400, 400);  // the next page has none
    CHECK(!reader.page_marked());
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderMark);
    CHECK(reader.marks().size() == 2 && reader.page_marked());
    // The list: a row each, in the book's order; the first goes back there.
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderMarks);
    CHECK(apart() && shell.targets().index_of(pip::ui::kTargetMarkRow + 1) >= 0 &&
          shell.targets().index_of(pip::ui::kTargetMarkRow + 2) < 0);
    tap_target(pip::ui::kTargetMarkRow);
    CHECK(reader.on_page() && book.page() == marked_page && reader.page_marked());
    // On a marked page the menu offers Unmark page instead.
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderMark);
    CHECK(reader.on_page() && !reader.page_marked() && reader.marks().size() == 1 && reader.take_marks_changed());
    // A larger text size: the page holding the other bookmark still shows it.
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderMarks);
    tap_target(pip::ui::kTargetMarkRow);
    CHECK(reader.page_marked());
    tap(240, 40);
    tap_target(pip::ui::kTargetReaderLarger);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Relayout);
    book.set_spec(pip::ui::reader_spec(reader.text_size()));
    book.set_pages(books::paginate(book.window(), book.layout()));
    reader.opened(&book);
    shell.reader_updated();
    shown = shell.render(canvas);
    CHECK(reader.on_page() && reader.page_marked() && reader.marks().size() == 1);
    // No room for more: no Mark page on an unmarked page, only a note.
    book.go_to_page(0);
    const std::vector<uint32_t> twelve = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110};
    reader.set_marks({5000}, false);
    tap(240, 40);
    CHECK(apart() && shell.targets().index_of(pip::ui::kTargetReaderMark) < 0);
    // A long list pages eleven rows at a time.
    reader.set_marks(twelve, true);
    tap_target(pip::ui::kTargetReaderMarks);
    CHECK(apart() && shell.targets().index_of(pip::ui::kTargetMarkRow + 10) >= 0 &&
          shell.targets().index_of(pip::ui::kTargetMarkDown) >= 0 && shell.targets().index_of(pip::ui::kTargetMarkUp) < 0);
    tap_target(pip::ui::kTargetMarkDown);
    CHECK(apart() && shell.targets().index_of(pip::ui::kTargetMarkRow) >= 0 &&
          shell.targets().index_of(pip::ui::kTargetMarkRow + 1) < 0 && shell.targets().index_of(pip::ui::kTargetMarkUp) >= 0);
    tap_target(pip::ui::kTargetMarkRow);
    CHECK(reader.on_page() && books::page_of(book.pages(), 110) == static_cast<size_t>(book.page()));

    pip::input::Event hold;
    hold.kind = pip::input::Kind::ButtonLong;
    hold.button = pip::input::Button::Up;
    shell.handle(hold, 1000);
    CHECK(shell.take_reader_request() == pip::ui::ReaderScreen::Request::Close);
    reader.closed();
    CHECK(reader.marks().empty());
    CHECK(shell.render(canvas) == Turn::PortraitCounter && canvas.width() == 480);
}

// Damaged and hostile files: nothing may crash or read out of bounds (run
// under the sanitizers), whatever comes back.
void test_damaged_input()
{
    uint32_t seed = 12345;
    const auto next = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    const std::string epub = small_epub();
    books::Inflater inflater;
    for (int round = 0; round < 300; ++round) {
        std::string damaged = epub;
        if (round % 3 == 0) {
            damaged.resize(next() % damaged.size());  // cut short
        } else {
            for (int flips = 1 + static_cast<int>(next() % 8); flips > 0; --flips) {
                damaged[next() % damaged.size()] = static_cast<char>(next());
            }
        }
        books::MemorySource source(damaged);
        books::StringSink text;
        books::BookMeta meta;
        if (books::prepare_epub(source, inflater, text, meta) == books::PrepareResult::Ok) {
            books::MemorySource book_text(text.bytes);
            books::Layout layout(pip::ui::reader_spec(1));
            books::TextWindow window(book_text, 32 * 1024);
            const std::vector<books::Cursor> pages = books::paginate(window, layout);
            CHECK(!pages.empty());
        }
        CHECK(meta.text_size == text.bytes.size() || meta.text_size == 0);
    }
    // Random bytes through the XML reader and the flattener, and straight into the layout.
    for (int round = 0; round < 200; ++round) {
        std::string junk(1 + next() % 3000, '\0');
        for (char &c : junk) {
            const uint32_t r = next();
            static constexpr char kMarkup[] = "<>&;/='\" !-[]";
            c = r % 4 == 0 ? kMarkup[r % (sizeof(kMarkup) - 1)] : static_cast<char>(r);
        }
        const std::string flat = flatten_one(junk);
        books::MemorySource source(round % 2 == 0 ? std::string_view(flat) : std::string_view(junk));
        books::Layout layout(pip::ui::reader_spec(static_cast<int>(round % 4)));
        books::TextWindow window(source, 32 * 1024);
        const std::vector<books::Cursor> pages = books::paginate(window, layout);
        for (const books::Cursor &start : pages) {
            books::Page page;
            layout.page(window, start, &page);
        }
        CHECK(!pages.empty());
    }
}

// A JPEG to decode: a gradient (dark top left, light bottom right) with a
// black square in its middle. Empty without libjpeg.
enum class JpegKind { Baseline, Progressive, Gray };
std::string make_jpeg(int width, int height, JpegKind kind = JpegKind::Baseline)
{
#ifdef PIP_HAVE_LIBJPEG
    jpeg_compress_struct info;
    jpeg_error_mgr errors;
    info.err = jpeg_std_error(&errors);
    jpeg_create_compress(&info);
    unsigned char *out = nullptr;
    unsigned long out_size = 0;
    jpeg_mem_dest(&info, &out, &out_size);
    info.image_width = static_cast<JDIMENSION>(width);
    info.image_height = static_cast<JDIMENSION>(height);
    const bool gray = kind == JpegKind::Gray;
    info.input_components = gray ? 1 : 3;
    info.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(&info);
    jpeg_set_quality(&info, 90, TRUE);
    if (kind == JpegKind::Progressive) {
        jpeg_simple_progression(&info);
    }
    jpeg_start_compress(&info, TRUE);
    std::vector<unsigned char> row(static_cast<size_t>(width) * info.input_components);
    while (info.next_scanline < info.image_height) {
        const int y = static_cast<int>(info.next_scanline);
        for (int x = 0; x < width; ++x) {
            const bool square = x >= width * 3 / 8 && x < width * 5 / 8 && y >= height * 3 / 8 && y < height * 5 / 8;
            const int value = square ? 0 : 40 + 200 * (x + y) / (width + height);
            for (int c = 0; c < info.input_components; ++c) {
                row[static_cast<size_t>(x) * info.input_components + c] = static_cast<unsigned char>(value);
            }
        }
        JSAMPROW pointer = row.data();
        jpeg_write_scanlines(&info, &pointer, 1);
    }
    jpeg_finish_compress(&info);
    jpeg_destroy_compress(&info);
    std::string bytes(reinterpret_cast<const char *>(out), out_size);
    std::free(out);
    return bytes;
#else
    (void)width;
    (void)height;
    (void)kind;
    return std::string();
#endif
}

int gray_at(const pip::gfx::GrayImage &image, int x, int y)
{
    return image.pixels[static_cast<size_t>(y) * image.width + x];
}

void test_covers()
{
    using books::CoverResult;
    using books::JpegResult;
    // The frame header, and the kinds the ROM's decoder takes.
    const std::string baseline = make_jpeg(640, 960);
    if (baseline.empty()) {
        std::printf("covers: no libjpeg on this host, skipped\n");
        CHECK(!books::jpeg_decoder_present());
        return;
    }
    CHECK(books::jpeg_decoder_present());
    const auto *data = reinterpret_cast<const uint8_t *>(baseline.data());
    books::JpegHeader header;
    CHECK(books::read_jpeg_header(data, baseline.size(), header) && header.width == 640 && header.height == 960 &&
          header.supported);
    const std::string progressive = make_jpeg(64, 96, JpegKind::Progressive);
    const std::string gray = make_jpeg(64, 96, JpegKind::Gray);
    CHECK(books::read_jpeg_header(reinterpret_cast<const uint8_t *>(progressive.data()), progressive.size(), header) &&
          header.width == 64 && !header.supported);
    CHECK(books::read_jpeg_header(reinterpret_cast<const uint8_t *>(gray.data()), gray.size(), header) &&
          !header.supported);
    CHECK(!books::read_jpeg_header(data, 3, header));
    CHECK(!books::read_jpeg_header(reinterpret_cast<const uint8_t *>("\x89PNG\r\n\x1a\n"), 8, header));
    CHECK(!books::read_jpeg_header(data, 40, header));  // cut off before the frame header

    // Decoding reduces as far as it can while staying at least the size asked for.
    pip::gfx::GrayImage image;
    CHECK(books::decode_jpeg(data, baseline.size(), 48, 72, image) == JpegResult::Ok && image.width == 80 &&
          image.height == 120);  // 1/8
    CHECK(books::decode_jpeg(data, baseline.size(), 300, 400, image) == JpegResult::Ok && image.width == 320 &&
          image.height == 480);  // 1/2
    CHECK(books::decode_jpeg(data, baseline.size(), 480, 800, image) == JpegResult::Ok && image.width == 640 &&
          image.height == 960);  // whole
    CHECK(gray_at(image, 5, 5) < 70 && gray_at(image, 630, 950) > 200 && gray_at(image, 320, 480) < 30);
    CHECK(books::decode_jpeg(reinterpret_cast<const uint8_t *>(progressive.data()), progressive.size(), 8, 8,
                             image) == JpegResult::Unsupported &&
          image.empty());
    CHECK(books::decode_jpeg(reinterpret_cast<const uint8_t *>(gray.data()), gray.size(), 8, 8, image) ==
          JpegResult::Unsupported);
    CHECK(books::decode_jpeg(reinterpret_cast<const uint8_t *>("hello"), 5, 8, 8, image) == JpegResult::NotJpeg);
    std::string damaged = baseline.substr(0, baseline.size() / 2);
    CHECK(books::decode_jpeg(reinterpret_cast<const uint8_t *>(damaged.data()), damaged.size(), 8, 8, image) !=
          JpegResult::Ok);

    // A cover fitted to a box: the thumbnail and the sleep screen's.
    CHECK(books::decode_cover(baseline, 48, 72, image) == CoverResult::Ok && image.width == 48 &&
          image.height == 72);
    CHECK(gray_at(image, 24, 36) < 30 && gray_at(image, 2, 2) < gray_at(image, 45, 69));
    CHECK(books::decode_cover(baseline, 480, 800, image) == CoverResult::Ok && image.width == 480 &&
          image.height == 720);
    CHECK(books::decode_cover(make_jpeg(200, 100), 480, 800, image) == CoverResult::Ok && image.width == 480 &&
          image.height == 240);  // smaller than the box: grown to fit
    CHECK(books::decode_cover(progressive, 48, 72, image) == CoverResult::Unsupported);
    CHECK(books::decode_cover(std::string("\x89PNG\r\n\x1a\n0000", 12), 48, 72, image) == CoverResult::Unsupported);
    CHECK(books::decode_cover(damaged, 48, 72, image) == CoverResult::Damaged);

    // Finding the cover in a book.
    books::Inflater inflater;
    const auto cover_of = [&](const std::string &epub, std::string &found) {
        books::MemorySource source(epub);
        return books::read_cover(source, inflater, found);
    };
    std::string found;
    // The package names images/cover.jpg (EPUB 2's meta); the small book lacks the file.
    CHECK(cover_of(small_epub(), found) == CoverResult::NoCover && found.empty());
    std::vector<ZipItem> items = {
        {"mimetype", "application/epub+zip", false},
        {"META-INF/container.xml", kContainer},
        {"OEBPS/content.opf", kPackage},
        {"OEBPS/Text/chapter 1.xhtml", chapter_one()},
        {"OEBPS/Text/chapter2.xhtml", kChapterTwo},
        {"OEBPS/images/cover.jpg", baseline, false},
        {"OEBPS/images/other-cover.jpg", gray, false},
    };
    CHECK(cover_of(make_zip(items), found) == CoverResult::Ok && found == baseline);
    // Without the package naming one: a JPEG named like a cover, before a PNG.
    std::string package = kPackage;
    package.erase(package.find("<meta name=\"cover\""), std::strlen("<meta name=\"cover\" content=\"cover-img\"/>"));
    items[2].data = package;
    items[5].name = "OEBPS/images/Cover.PNG";
    items[5].data = "\x89PNG";
    CHECK(cover_of(make_zip(items), found) == CoverResult::Ok && found == gray);
    items.pop_back();
    CHECK(cover_of(make_zip(items), found) == CoverResult::Ok && found == "\x89PNG");
    items.pop_back();
    CHECK(cover_of(make_zip(items), found) == CoverResult::NoCover);
    CHECK(cover_of("not a book", found) == CoverResult::Damaged);
}

// A real book, when PIP_TEST_BOOK names one.
void test_real_book()
{
    const char *path = std::getenv("PIP_TEST_BOOK");
    if (path == nullptr) {
        return;
    }
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string bytes = buffer.str();
    books::MemorySource source(bytes);
    books::Inflater inflater;
    books::StringSink text;
    books::BookMeta meta;
    CHECK(books::prepare_epub(source, inflater, text, meta) == books::PrepareResult::Ok);
    {
        books::MemorySource again(bytes);
        std::string image;
        const books::CoverResult found = books::read_cover(again, inflater, image);
        pip::gfx::GrayImage thumb;
        pip::gfx::GrayImage whole;
        const books::CoverResult small = books::decode_cover(image, 48, 72, thumb);
        const books::CoverResult large = books::decode_cover(image, pip::ui::kBookSleepCoverW, pip::ui::kBookSleepCoverH, whole);
        std::printf("real book: cover %s (%zu bytes), thumbnail %s %dx%d, whole %s %dx%d\n",
                    books::cover_result_name(found), image.size(), books::cover_result_name(small), thumb.width,
                    thumb.height, books::cover_result_name(large), whole.width, whole.height);
    }
    books::MemorySource book_text(text.bytes);
    for (int size = 0; size < pip::ui::kReaderSizes; ++size) {
        books::Layout layout(pip::ui::reader_spec(size));
        books::TextWindow window(book_text, 32 * 1024);
        const std::vector<books::Cursor> pages = books::paginate(window, layout);
        std::string seen;
        for (const books::Cursor &start : pages) {
            books::Page page;
            layout.page(window, start, &page);
            seen += page_visible(page);
        }
        std::string expected;
        for (size_t i = 0; i < text.bytes.size(); ++i) {
            if (text.bytes.compare(i, 2, "\xC2\xAD") == 0) {
                ++i;  // soft hyphens aren't drawn
                continue;
            }
            if (static_cast<unsigned char>(text.bytes[i]) > 0x20) {
                expected.push_back(text.bytes[i]);
            }
        }
        // The layout adds hyphens at soft hyphens and bullets to list items:
        // compare without any of either.
        const auto strip = [](std::string text) {
            for (const char *mark : {"-", "\xE2\x80\xA2"}) {
                for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at)) {
                    text.erase(at, std::strlen(mark));
                }
            }
            return text;
        };
        seen = strip(seen);
        expected = strip(expected);
        CHECK(seen == expected);
        if (seen != expected) {
            size_t at = 0;
            while (at < seen.size() && at < expected.size() && seen[at] == expected[at]) {
                ++at;
            }
            const size_t from = at > 60 ? at - 60 : 0;
            std::printf("  differs at %zu of %zu/%zu:\n  seen     ...%s\n  expected ...%s\n", at, seen.size(),
                        expected.size(), seen.substr(from, 100).c_str(), expected.substr(from, 100).c_str());
        }
        std::printf("real book, size %d: %zu pages\n", size, pages.size());
    }
}

}  // namespace

int main()
{
    test_xml();
    test_paths();
    test_file_source();
    test_zip();
    test_epub();
    test_flatten();
    test_prepare_epub();
    test_txt();
    test_layout();
    test_layout_details();
    test_card_error_while_laying_out();
    test_open_book();
    test_places();
    test_bookmarks();
    test_quarter_turn_and_refresh();
    test_reader_screen();
    test_reader_portrait();
    test_damaged_input();
    test_covers();
    test_real_book();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

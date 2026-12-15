// Prepares a real book the way Pip does, then lays out and renders its pages.
//   host/build/pip_book BOOK.epub|BOOK.txt OUT_DIR [SIZE 0-3] [PAGE...]
// Writes OUT_DIR/text.pt (the book text), OUT_DIR/book.json and, for each
// PAGE (default: the first five and the middle one), OUT_DIR/page-N.png, as
// the panel shows it in portrait. For an EPUB with a cover Pip can decode, also
// OUT_DIR/cover-library.png (the library row, as a mono refresh shows it) and
// OUT_DIR/cover-sleep-portrait.png and cover-sleep-landscape.png (the sleep
// screen). Prints timings and counts.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "pip/books/book.h"
#include "pip/books/cover.h"
#include "pip/gfx/canvas.h"
#include "pip/gfx/fonts.h"
#include "pip/ui/reader_fonts.h"
#include "pip/ui/reader_screen.h"
#include "pip/ui/screens.h"
#include "png.h"

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

bool ends_with(const std::string &s, const char *suffix)
{
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

// The cover as Pip shows it: in the library and on the sleep screen.
void write_covers(const std::string &bytes, const pip::books::BookMeta &meta, const std::string &out_dir)
{
    pip::books::MemorySource source(bytes);
    pip::books::Inflater inflater;
    std::string image;
    auto start = Clock::now();
    pip::books::CoverResult result = pip::books::read_cover(source, inflater, image);
    pip::gfx::GrayImage thumb;
    pip::gfx::GrayImage whole;
    if (result == pip::books::CoverResult::Ok) {
        result = pip::books::decode_cover(image, pip::ui::ReaderScreen::kCoverW, pip::ui::ReaderScreen::kCoverH, thumb);
    }
    if (result == pip::books::CoverResult::Ok) {
        result = pip::books::decode_cover(image, pip::ui::kBookSleepCoverW, pip::ui::kBookSleepCoverH, whole);
    }
    std::printf("cover: %s in %.0f ms (%zu bytes); thumbnail %dx%d, whole %dx%d\n",
                pip::books::cover_result_name(result), ms_since(start), image.size(), thumb.width, thumb.height,
                whole.width, whole.height);
    std::vector<uint8_t> frame(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas canvas(pip::gfx::kScreenHeight, pip::gfx::kScreenWidth, frame.data());
    canvas.clear(pip::gfx::Gray::White);
    pip::ui::ReaderScreen library;
    pip::ui::LibraryEntry entry;
    entry.file = "book.epub";
    entry.title = meta.title;
    entry.author = meta.author;
    entry.percent = 34;
    entry.cover = pip::gfx::view_of(thumb);
    library.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, {entry});
    pip::ui::HitList targets;
    library.render(canvas, targets, pip::ui::Expression::Neutral);
    write_canvas_png(out_dir + "/cover-library.png", canvas, true);
    pip::ui::SleepView view;
    view.battery_percent = 64;
    view.since = "9:14 pm";
    pip::ui::BookSleep book;
    book.title = meta.title.c_str();
    book.author = meta.author.c_str();
    book.percent = 34;
    book.cover = pip::gfx::view_of(whole);
    pip::ui::draw_book_sleep(canvas, view, book);
    write_canvas_png(out_dir + "/cover-sleep-portrait.png", canvas);
    pip::gfx::Canvas flat(pip::gfx::kScreenWidth, pip::gfx::kScreenHeight, frame.data());
    pip::ui::draw_book_sleep(flat, view, book);
    write_canvas_png(out_dir + "/cover-sleep-landscape.png", flat);
}

}  // namespace

int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s BOOK OUT_DIR [SIZE 0-3] [PAGE...]\n", argv[0]);
        return 2;
    }
    const std::string path = argv[1];
    const std::string out_dir = argv[2];
    const int size = argc > 3 ? std::atoi(argv[3]) : pip::ui::kReaderDefaultSize;

    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string bytes = buffer.str();
    if (bytes.empty()) {
        std::fprintf(stderr, "can't read %s\n", path.c_str());
        return 1;
    }
    pip::books::MemorySource source(bytes);
    pip::books::StringSink text;
    pip::books::BookMeta meta;
    auto start = Clock::now();
    pip::books::PrepareResult result;
    if (ends_with(path, ".txt")) {
        result = pip::books::prepare_txt(source, text, meta);
    } else {
        pip::books::Inflater inflater;
        result = pip::books::prepare_epub(source, inflater, text, meta);
    }
    std::printf("prepare: %s in %.0f ms; %zu bytes of book text from %zu\n",
                pip::books::prepare_result_name(result), ms_since(start), text.bytes.size(), bytes.size());
    if (result != pip::books::PrepareResult::Ok) {
        return 1;
    }
    std::printf("title: %s\nauthor: %s\nchapters: %zu\n", meta.title.c_str(), meta.author.c_str(),
                meta.chapters.size());
    for (size_t i = 0; i < meta.chapters.size() && i < 8; ++i) {
        std::printf("  %u %*s%s\n", meta.chapters[i].offset, meta.chapters[i].depth * 2, "",
                    meta.chapters[i].title.c_str());
    }
    std::ofstream(out_dir + "/text.pt", std::ios::binary) << text.bytes;
    std::ofstream(out_dir + "/book.json", std::ios::binary) << pip::books::meta_to_json(meta);

    if (!ends_with(path, ".txt")) {
        write_covers(bytes, meta, out_dir);
    }

    pip::books::MemorySource book_text(text.bytes);
    pip::books::OpenBook book(book_text, meta, pip::ui::reader_spec(size));
    start = Clock::now();
    std::vector<pip::books::Cursor> pages = pip::books::paginate(book.window(), book.layout());
    std::printf("paginate (size %d, %d px): %zu pages in %.0f ms\n", size, pip::ui::reader_size_px(size),
                pages.size(), ms_since(start));
    book.set_pages(pages);

    std::vector<int> wanted;
    for (int i = 4; i < argc; ++i) {
        wanted.push_back(std::atoi(argv[i]));
    }
    if (wanted.empty()) {
        wanted = {0, 1, 2, 3, 4, static_cast<int>(pages.size() / 2)};
    }
    std::vector<uint8_t> frame(pip::gfx::kGrayFrameBytes);
    for (int n : wanted) {
        book.go_to_page(n);
        pip::gfx::Canvas canvas(pip::gfx::kScreenHeight, pip::gfx::kScreenWidth, frame.data());
        canvas.clear(pip::gfx::Gray::White);
        const pip::books::Page &page = book.current();
        pip::books::draw_page(canvas, page, book.layout());
        char footer[48];
        std::snprintf(footer, sizeof(footer), "%d / %d", book.page() + 1, book.page_count());
        canvas.draw_text(24, 800 - 16, footer, pip::gfx::fonts::ui_sans_20, pip::gfx::Gray::Black);
        const std::string png = out_dir + "/page-" + std::to_string(book.page()) + ".png";
        write_canvas_png(png, canvas, true);
        std::printf("page %d: %zu runs, starts at %u (state %02x) -> %s\n", book.page(), page.runs.size(),
                    page.start.offset, page.start.state, png.c_str());
    }
    return 0;
}

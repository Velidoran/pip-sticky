#include "pip/storage/record_file.h"

#include <algorithm>
#include <string_view>

#include <cstdio>

#include <sys/stat.h>

namespace pip::storage {

std::string read_file(const std::string &path)
{
    struct stat info = {};
    if (stat(path.c_str(), &info) != 0 || info.st_size <= 0 ||
        static_cast<size_t>(info.st_size) > kMaxRecordBytes) {
        return {};
    }
    FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return {};
    }
    std::string contents(static_cast<size_t>(info.st_size), '\0');
    size_t got = 0;
    while (got < contents.size()) {
        const size_t n = std::fread(contents.data() + got, 1, contents.size() - got, file);
        if (n == 0) {
            break;
        }
        got += n;
    }
    std::fclose(file);
    return got == contents.size() ? contents : std::string();
}

int set_aside(const std::string &path)
{
    int kept = 0;
    for (const char *suffix : {"", ".tmp", ".bak"}) {
        const std::string copy = path + suffix;
        const std::string bad = copy + ".bad";
        struct stat info = {};
        if (stat(copy.c_str(), &info) != 0 || info.st_size <= 0) {
            continue;
        }
        std::remove(bad.c_str());
        kept += std::rename(copy.c_str(), bad.c_str()) == 0 ? 1 : 0;
    }
    return kept;
}

bool looks_like_littlefs(const uint8_t *block, size_t size)
{
    return std::string_view(reinterpret_cast<const char *>(block), std::min(size, kSuperblockBytes)).find("littlefs") !=
           std::string_view::npos;
}

}  // namespace pip::storage

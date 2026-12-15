// Pwnagotchi advertisements in PCAP files, through the firmware's codec
// (pip_social). Classic PCAP only, with radiotap (linktype 127, as spike F2
// writes) or bare 802.11 (105, taken to have no FCS).
//
//   pip_pwn decode [--fields] <file.pcap>   decode every frame; --fields also
//                                            prints names and IDs
//   pip_pwn build <advert.json> <out.pcap>  one Pip-built advertisement, with
//                                            radiotap and FCS as received on air
//
// Without --fields nothing identifying is printed: real captures hold other
// people's device names and keys.
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "pip/social/pwnagotchi.h"

namespace pwn = pip::social::pwn;

namespace {

constexpr uint32_t kLinkRadiotap = 127;
constexpr uint32_t kLinkDot11 = 105;
constexpr uint8_t kSession[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};

uint32_t crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

uint32_t get32(const uint8_t *p, bool swap)
{
    return swap ? (uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3])
                : (uint32_t{p[3]} << 24 | uint32_t{p[2]} << 16 | uint32_t{p[1]} << 8 | p[0]);
}

void put16(std::vector<uint8_t> &out, uint16_t value)
{
    out.push_back(value & 0xFF);
    out.push_back(value >> 8);
}

void put32(std::vector<uint8_t> &out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<uint8_t>(value >> (8 * i)));
    }
}

bool read_file(const char *path, std::vector<uint8_t> &out)
{
    FILE *file = std::fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    uint8_t buffer[4096];
    size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        out.insert(out.end(), buffer, buffer + got);
    }
    std::fclose(file);
    return true;
}

// Finds the 802.11 frame inside a radiotap record; fcs is set when the
// radiotap flags say the frame ends with one.
bool skip_radiotap(const uint8_t *data, size_t length, size_t &offset, bool &fcs)
{
    if (length < 8 || data[0] != 0) {
        return false;
    }
    const size_t header = data[2] | data[3] << 8;
    if (header < 8 || header > length) {
        return false;
    }
    size_t at = 4;
    uint32_t present = 0;
    bool first = true;
    uint32_t first_word = 0;
    do {
        if (at + 4 > header) {
            return false;
        }
        present = get32(data + at, false);
        if (first) {
            first_word = present;
            first = false;
        }
        at += 4;
    } while (present & 0x80000000u);
    fcs = false;
    if (first_word & 0x1) {  // TSFT: 8 bytes, 8-aligned
        at = (at + 7) & ~size_t{7};
        at += 8;
    }
    if ((first_word & 0x2) && at < header) {  // flags
        fcs = (data[at] & 0x10) != 0;
    }
    offset = header;
    return true;
}

void print_fields(const pwn::Advert &a)
{
    std::printf("    name \"%s\", face \"%s\", version \"%s\", grid_version \"%s\"\n", a.name, a.face, a.version,
                a.grid_version);
    std::printf("    pwnd_run %" PRId64 ", pwnd_tot %" PRId64 ", uptime %" PRId64 " s, epoch %" PRId64
                ", timestamp %" PRId64 "\n",
                a.pwnd_run, a.pwnd_tot, a.uptime_s, a.epoch, a.timestamp);
    std::printf("    identity %s, session %02x:%02x:%02x:%02x:%02x:%02x\n", a.identity, a.session_id[0],
                a.session_id[1], a.session_id[2], a.session_id[3], a.session_id[4], a.session_id[5]);
}

int decode(const char *path, bool fields)
{
    std::vector<uint8_t> file;
    if (!read_file(path, file) || file.size() < 24) {
        std::fprintf(stderr, "%s: can't read a PCAP header\n", path);
        return 2;
    }
    const uint32_t magic = get32(file.data(), false);
    bool swap = false;
    if (magic == 0xA1B2C3D4u || magic == 0xA1B23C4Du) {
        swap = false;
    } else if (magic == 0xD4C3B2A1u || magic == 0x4D3CB2A1u) {
        swap = true;
    } else {
        std::fprintf(stderr, "%s: not a classic PCAP file (pcapng isn't supported)\n", path);
        return 2;
    }
    const uint32_t link = get32(file.data() + 20, swap);
    if (link != kLinkRadiotap && link != kLinkDot11) {
        std::fprintf(stderr, "%s: linktype %" PRIu32 " isn't 802.11\n", path, link);
        return 2;
    }
    int frames = 0;
    int decoded = 0;
    size_t at = 24;
    while (at + 16 <= file.size()) {
        const uint32_t captured = get32(file.data() + at + 8, swap);
        const uint32_t original = get32(file.data() + at + 12, swap);
        at += 16;
        if (captured > file.size() - at) {
            std::printf("frame %d: record runs past the end of the file\n", frames + 1);
            break;
        }
        const uint8_t *data = file.data() + at;
        at += captured;
        ++frames;
        size_t offset = 0;
        bool fcs = false;
        if (link == kLinkRadiotap && !skip_radiotap(data, captured, offset, fcs)) {
            std::printf("frame %d: bad radiotap header\n", frames);
            continue;
        }
        size_t length = captured - offset;
        const uint8_t *frame = data + offset;
        if (captured < original) {
            std::printf("frame %d: truncated by the capture (%" PRIu32 " of %" PRIu32 " bytes)\n", frames, captured,
                        original);
            continue;
        }
        if (fcs) {
            if (length < 4) {
                std::printf("frame %d: too short for its FCS\n", frames);
                continue;
            }
            length -= 4;
            const uint32_t stored = uint32_t{frame[length]} | uint32_t{frame[length + 1]} << 8 |
                                    uint32_t{frame[length + 2]} << 16 | uint32_t{frame[length + 3]} << 24;
            if (stored != crc32(frame, length)) {
                std::printf("frame %d: bad FCS\n", frames);
                continue;
            }
        }
        if (!pwn::is_candidate(frame, length)) {
            continue;  // other traffic
        }
        pwn::Advert advert;
        const pwn::Result result = pwn::decode(frame, length, advert);
        std::printf("frame %d: %s, %zu-byte frame%s, %u chunks, %zu-byte payload\n", frames, pwn::result_name(result),
                    length, fcs ? " (FCS checked)" : "", advert.chunks, advert.payload_bytes);
        if (result == pwn::Result::Ok) {
            ++decoded;
            if (fields) {
                print_fields(advert);
            }
        }
    }
    std::printf("%d frames, %d advertisements decoded\n", frames, decoded);
    return 0;
}

int build(const char *json_path, const char *out_path)
{
    std::vector<uint8_t> json;
    if (!read_file(json_path, json)) {
        std::fprintf(stderr, "%s: can't read\n", json_path);
        return 2;
    }
    while (!json.empty() && (json.back() == '\n' || json.back() == '\r')) {
        json.pop_back();
    }
    std::vector<uint8_t> frame(2400);
    const size_t length = pwn::build(kSession, reinterpret_cast<const char *>(json.data()), json.size(), frame.data(),
                                     frame.size());
    if (length == 0) {
        std::fprintf(stderr, "%s: empty or over %zu bytes\n", json_path, pwn::kMaxPayload);
        return 2;
    }
    frame.resize(length);
    put32(frame, crc32(frame.data(), frame.size()));

    // Radiotap as a receiver reports it: flags (FCS at end), channel 6, -40 dBm.
    std::vector<uint8_t> record = {0, 0, 15, 0};
    put32(record, (1u << 1) | (1u << 3) | (1u << 5));
    record.push_back(0x10);  // flags: FCS at end
    record.push_back(0);     // pad: the channel field is 2-aligned
    put16(record, 2437);
    put16(record, 0x00A0);   // 2 GHz, CCK
    record.push_back(static_cast<uint8_t>(-40));
    record.insert(record.end(), frame.begin(), frame.end());

    std::vector<uint8_t> out;
    put32(out, 0xA1B2C3D4u);
    put16(out, 2);
    put16(out, 4);
    put32(out, 0);
    put32(out, 0);
    put32(out, 65535);
    put32(out, kLinkRadiotap);
    put32(out, 1793000000u);
    put32(out, 0);
    put32(out, static_cast<uint32_t>(record.size()));
    put32(out, static_cast<uint32_t>(record.size()));
    out.insert(out.end(), record.begin(), record.end());

    FILE *file = std::fopen(out_path, "wb");
    if (file == nullptr || std::fwrite(out.data(), 1, out.size(), file) != out.size()) {
        std::fprintf(stderr, "%s: can't write\n", out_path);
        if (file != nullptr) {
            std::fclose(file);
        }
        return 2;
    }
    std::fclose(file);
    std::printf("%s: one %zu-byte advertisement (%zu-byte payload) with radiotap and FCS\n", out_path, length,
                json.size());
    return 0;
}

}  // namespace

int main(int argc, char **argv)
{
    if (argc == 3 && std::strcmp(argv[1], "decode") == 0) {
        return decode(argv[2], false);
    }
    if (argc == 4 && std::strcmp(argv[1], "decode") == 0 && std::strcmp(argv[2], "--fields") == 0) {
        return decode(argv[3], true);
    }
    if (argc == 4 && std::strcmp(argv[1], "build") == 0) {
        return build(argv[2], argv[3]);
    }
    std::fprintf(stderr, "usage: pip_pwn decode [--fields] <file.pcap>\n       pip_pwn build <advert.json> <out.pcap>\n");
    return 2;
}

#pragma once
// A minimal zip writer (entries stored, not compressed) for the Office files the engine writes: .docx, .xlsx, .pptx.
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace zipwrite {

inline uint32_t crc32(const std::string& s) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : s) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

class Zip {
public:
    void add(const std::string& name, const std::string& data) {
        Entry e{name, crc32(data), static_cast<uint32_t>(data.size()), static_cast<uint32_t>(out_.size())};
        entries_.push_back(e);
        u32(0x04034b50); u16(20); u16(0x0800); u16(0); u16(time_); u16(date_);
        u32(e.crc); u32(e.size); u32(e.size); u16(static_cast<uint16_t>(name.size())); u16(0);
        out_ += name; out_ += data;
    }
    std::string finish() {
        const uint32_t start = static_cast<uint32_t>(out_.size());
        for (const Entry& e : entries_) {
            u32(0x02014b50); u16(20); u16(20); u16(0x0800); u16(0); u16(time_); u16(date_);
            u32(e.crc); u32(e.size); u32(e.size); u16(static_cast<uint16_t>(e.name.size()));
            u16(0); u16(0); u16(0); u16(0); u32(0); u32(e.offset);
            out_ += e.name;
        }
        const uint32_t len = static_cast<uint32_t>(out_.size()) - start;
        u32(0x06054b50); u16(0); u16(0); u16(static_cast<uint16_t>(entries_.size())); u16(static_cast<uint16_t>(entries_.size()));
        u32(len); u32(start); u16(0);
        return out_;
    }
    Zip() {
        const time_t now = time(nullptr);
        tm t{};
#ifdef _WIN32
        localtime_s(&t, &now);
#else
        localtime_r(&now, &t);
#endif
        time_ = static_cast<uint16_t>((t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2));
        date_ = static_cast<uint16_t>(((t.tm_year + 1900 - 1980) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday);
    }
private:
    struct Entry { std::string name; uint32_t crc, size, offset; };
    void u16(uint16_t v) { out_.push_back(static_cast<char>(v & 0xFF)); out_.push_back(static_cast<char>(v >> 8)); }
    void u32(uint32_t v) { u16(static_cast<uint16_t>(v & 0xFFFF)); u16(static_cast<uint16_t>(v >> 16)); }
    std::string out_;
    std::vector<Entry> entries_;
    uint16_t time_ = 0, date_ = 0;
};

} // namespace zipwrite

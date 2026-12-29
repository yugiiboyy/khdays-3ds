// Eine Datei am Stueck von der SD-Karte
#pragma once
#include <cstdint>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <string>
inline std::string kh_last_path;                // die zuletzt gelesene .mdlx: ihr Laden braucht sie zweimal
inline std::vector<std::uint8_t> kh_last_bytes; // beim zweiten Mal hergegeben
inline bool kh_read_whole(const char *path, std::vector<std::uint8_t> &out)
{
    if (kh_last_path == path && !kh_last_bytes.empty()) {
        out = std::move(kh_last_bytes);
        kh_last_bytes = {};
        kh_last_path.clear();
        return true;
    }
    struct stat s;
    const int f = open(path, O_RDONLY);
    if (f < 0)
        return false;
    if (fstat(f, &s) != 0) {
        close(f);
        return false;
    }
    out.resize(static_cast<std::size_t>(s.st_size));
    std::size_t at = 0;
    while (at < out.size()) {
        const auto n = read(f, out.data() + at, out.size() - at);
        if (n <= 0)
            break;
        at += static_cast<std::size_t>(n);
    }
    close(f);
    return at == out.size();
}

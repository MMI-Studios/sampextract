#include "text_encoding.hpp"
#include <iostream>

int main() {
    const std::string valid[] = {
        "", "song.it", "caf\xc3\xa9.it", "\xe9\x9f\xb3\xe6\xa5\xbd.it",
        "\xf0\x9f\x8e\xb5.it", "\xc2\x80", "\xdf\xbf", "\xe0\xa0\x80",
        "\xed\x9f\xbf", "\xee\x80\x80", "\xef\xbf\xbf", "\xf0\x90\x80\x80", "\xf4\x8f\xbf\xbf"
    };
    const std::string invalid[] = {
        "caf\xe9.it", "\x80", "\xc0\xaf", "\xc1\xbf", "\xc2", "\xc2!",
        "\xe0\x80\xaf", "\xe9\x9f", "\xed\xa0\x80", "\xed\xbf\xbf",
        "\xf0\x80\x80\xaf", "\xf0\x9f\x8e", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xff"
    };
    for (const auto& text : valid) {
        if (!samp::valid_utf8(text)) { std::cerr << "Valid UTF-8 rejected\n"; return 1; }
    }
    for (const auto& text : invalid) {
        if (samp::valid_utf8(text) || !samp::valid_utf8(samp::latin1(text))) {
            std::cerr << "Invalid UTF-8 accepted or fallback invalid\n"; return 1;
        }
    }
    if (samp::latin1("caf\xe9.it") != "caf\xc3\xa9.it") {
        std::cerr << "Latin-1 fallback changed the name\n"; return 1;
    }
    return 0;
}

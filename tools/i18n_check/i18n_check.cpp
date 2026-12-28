// Offline check of the menu translation tables (console output only). Fails (exit 1, last line PROBLEMS) on: texts in
// two tables with different translations, four-language entries missing a language, single-language (lang_<code>.cpp)
// keys given two different texts, translations whose {} placeholders or "##id" tail differ from the English text,
// French texts whose spaces before ; : ? ! were not made no-break ones.
// Informational lines (never a failure): how many keys each single-language table translates, keys of those tables
// that no tr_*.cpp table has any more (stale), and whether i18n/keys.tsv still lists exactly the current keys.
// Build and run (x86 Native Tools prompt, from the repository root; the release script does the same):
//   cl /nologo /std:c++20 /utf-8 /EHsc /I. /Iui /Iframework tools\i18n_check\i18n_check.cpp ui\i18n.cpp i18n\tr_*.cpp i18n\lang_*.cpp user32.lib /Fe:%TEMP%\i18n_check.exe
// On Linux, run by Wine from the repository root as tools/menu_check/run.py runs its program:
//   i686-w64-mingw32-g++-posix -static -std=c++20 -O1 -w -Wl,--stack,8388608 -I. -Iui -Iframework tools/i18n_check/i18n_check.cpp ui/i18n.cpp i18n/tr_*.cpp i18n/lang_*.cpp -luser32 -o i18n_check.exe
#include "ui/i18n.h"
#include <cstdio>
#include <fstream>
#include <set>
#include <string>

namespace {

// The key column of i18n/keys.tsv, unescaped (tools/i18n_keys.pl writes \t, \n, \r and \\ as escapes)
bool ReadTsvKeys(const char* path, std::set<std::string>& keys) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string line;
    bool header = true;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (header) {
            header = false;
            continue;
        }
        const std::string field = line.substr(0, line.find('\t'));
        std::string key;
        for (size_t i = 0; i < field.size(); i++) {
            if (field[i] == '\\' && i + 1 < field.size()) {
                const char c = field[++i];
                key += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            } else {
                key += field[i];
            }
        }
        keys.insert(key);
    }
    return true;
}

} // namespace

int main() {
    const std::string tables = I18n::TableProblems();
    const std::string placeholders = I18n::PlaceholderProblems();
    std::printf("%s", tables.c_str());
    if (!placeholders.empty()) std::printf("placeholders differ:\n%s", placeholders.c_str());

    std::printf("coverage of the single-language tables:\n%s", I18n::Coverage().c_str());
    std::set<std::string> current, tsv;
    for (std::string_view k : I18n::AllKeys()) current.emplace(k);
    if (!ReadTsvKeys("i18n\\keys.tsv", tsv)) std::printf("note: i18n\\keys.tsv not found (run perl tools/i18n_keys.pl)\n");
    else if (tsv != current)
        std::printf("note: i18n\\keys.tsv is out of date (%zu keys listed, %zu in the tables): run perl tools/i18n_keys.pl\n", tsv.size(), current.size());
    else std::printf("i18n\\keys.tsv is up to date (%zu keys)\n", current.size());

    // What the menu shows in French has no plain space before ; : ? ! (a line could start with the mark)
    I18n::SetChoice(I18n::FromCode("fr"));
    size_t loose = 0;
    for (std::string_view k : I18n::AllKeys()) {
        const std::string_view shown = I18n::Tr(k);
        for (size_t i = shown.find(' '); i != std::string_view::npos && shown.substr(i, 3) != " ##"; i = shown.find(' ', i + 1))
            if (i && i + 1 < shown.size() && std::string_view(";:?!").find(shown[i + 1]) != std::string_view::npos) loose++;
    }
    if (loose) std::printf("French texts with a space a line can break at before a mark: %zu\n", loose);

    const bool ok = tables.empty() && placeholders.empty() && !loose;
    std::printf("%s\n", ok ? "OK" : "PROBLEMS");
    return ok ? 0 : 1;
}

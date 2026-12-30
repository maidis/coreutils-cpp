// dircolors — color setup for ls (GNU Coreutils drop-in).
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <format>
#include <print>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kDefaultDatabase = R"(# Configuration file for dircolors (coreutils-cpp)
TERM xterm*
TERM screen*
TERM tmux*
TERM rxvt*
TERM alacritty*
TERM foot*
TERM kitty*
TERM linux
TERM vt100
RESET 0
DIR 01;34
LINK 01;36
FIFO 40;33
SOCK 01;35
BLK 40;33;01
CHR 40;33;01
ORPHAN 40;31;01
SETUID 37;41
SETGID 30;43
STICKY_OTHER_WRITABLE 30;42
OTHER_WRITABLE 34;42
STICKY 37;44
EXEC 01;32
.tar 01;31
.tgz 01;31
.gz 01;31
.bz2 01;31
.xz 01;31
.zst 01;31
.zip 01;31
.jpg 01;35
.jpeg 01;35
.png 01;35
.gif 01;35
.svg 01;35
.webp 01;35
.mp4 01;35
.mkv 01;35
.mp3 00;36
.flac 00;36
.ogg 00;36
)";

constexpr std::array<std::pair<std::string_view, std::string_view>, 15> kKeyMap = {{
    {"RESET", "rs"}, {"DIR", "di"}, {"LINK", "ln"}, {"MULTIHARDLINK", "mh"},
    {"FIFO", "pi"}, {"SOCK", "so"}, {"DOOR", "do"}, {"BLK", "bd"},
    {"CHR", "cd"}, {"ORPHAN", "or"}, {"MISSING", "mi"}, {"SETUID", "su"},
    {"SETGID", "sg"}, {"STICKY_OTHER_WRITABLE", "tw"}, {"OTHER_WRITABLE", "ow"},
}};

std::string_view map_keyword(std::string_view kw) noexcept {
    if (kw == "STICKY") return "st";
    if (kw == "EXEC") return "ex";
    if (kw == "NORMAL" || kw == "NORM") return "no";
    if (kw == "FILE") return "fi";
    for (const auto& [k, code] : kKeyMap) {
        if (k == kw) return code;
    }
    return {};
}

std::string build_ls_colors(std::string_view db_text) {
    std::string result;
    std::size_t pos = 0;
    while (pos < db_text.size()) {
        std::size_t eol = db_text.find('\n', pos);
        if (eol == std::string_view::npos) eol = db_text.size();
        std::string_view line = db_text.substr(pos, eol - pos);
        pos = eol + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const auto hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
        if (line.empty()) continue;

        std::size_t sp = 0;
        while (sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
        const std::string_view key = line.substr(0, sp);
        while (sp < line.size() && std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
        std::string_view val = line.substr(sp);
        while (!val.empty() && std::isspace(static_cast<unsigned char>(val.back()))) val.remove_suffix(1);
        if (val.empty() || key == "TERM" || key == "COLORTERM" || key == "OPTIONS") continue;

        if (key.starts_with('.')) {
            result += std::format("*{}={}:", key, val);
        } else if (key.starts_with('*')) {
            result += std::format("{}={}:", key, val);
        } else if (auto code = map_keyword(key); !code.empty()) {
            result += std::format("{}={}:", code, val);
        }
    }
    return result;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "dircolors");

    enum OptId : int { kPrintLsColors = 1000, kHelp, kVersion };
    constexpr std::array<coreutils::args::OptionSpec, 9> kOpts = {{
        {'b', "sh", coreutils::args::ArgRequirement::None, 'b'},
        {'\0', "bourne-shell", coreutils::args::ArgRequirement::None, 'b'},
        {'c', "csh", coreutils::args::ArgRequirement::None, 'c'},
        {'\0', "c-shell", coreutils::args::ArgRequirement::None, 'c'},
        {'p', "print-database", coreutils::args::ArgRequirement::None, 'p'},
        {'\0', "print-ls-colors", coreutils::args::ArgRequirement::None, kPrintLsColors},
        {'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
        {'\0', "print-ls", coreutils::args::ArgRequirement::None, kPrintLsColors},
    }};
    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(kHelp)) {
        std::println("Usage: {} [OPTION]... [FILE]", prog);
        std::println("Output commands to set the LS_COLORS environment variable.\n");
        std::println("  -b, --sh, --bourne-shell    output Bourne shell code to set LS_COLORS");
        std::println("  -c, --csh, --c-shell        output C shell code to set LS_COLORS");
        std::println("  -p, --print-database        output defaults");
        std::println("      --print-ls-colors       output fully escaped colors for display");
        std::println("      --help                  display this help and exit");
        std::println("      --version               output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version("dircolors");
        return coreutils::exit_code::kSuccess;
    }

    if (parsed->has('p')) {
        std::print("{}", kDefaultDatabase);
        return coreutils::exit_code::kSuccess;
    }

    std::string db(kDefaultDatabase);
    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->operands.size() == 1) {
        auto d = coreutils::io::read_all_file(parsed->operands[0], false);
        if (!d) { coreutils::error_msg(prog, "{}", d.error()); return coreutils::exit_code::kFailure; }
        db = std::move(*d);
    }

    const std::string ls_colors = build_ls_colors(db);

    if (parsed->has_id(kPrintLsColors)) {
        std::size_t pos = 0;
        while (pos < ls_colors.size()) {
            std::size_t colon = ls_colors.find(':', pos);
            if (colon == std::string::npos) break;
            const std::string_view entry(ls_colors.data() + pos, colon - pos);
            pos = colon + 1;
            const auto eq = entry.find('=');
            if (eq != std::string_view::npos) {
                std::println("\x1b[{}m{}\t{}\x1b[0m", entry.substr(eq + 1), entry.substr(0, eq), entry.substr(eq + 1));
            }
        }
        return coreutils::exit_code::kSuccess;
    }

    bool csh = parsed->has('c');
    if (!parsed->has('b') && !csh) {
        if (auto sh = coreutils::platform::get_env_var("SHELL")) {
            csh = sh->ends_with("csh") || sh->ends_with("tcsh");
        }
    }

    if (csh) {
        std::println("setenv LS_COLORS '{}'", ls_colors);
    } else {
        std::println("LS_COLORS='{}';", ls_colors);
        std::println("export LS_COLORS");
    }
    return coreutils::exit_code::kSuccess;
}

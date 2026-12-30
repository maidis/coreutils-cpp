// multicall_main.cpp — Single-binary BusyBox/uutils-style dispatcher for all 107 coreutils-cpp utilities.
//
// When built with `-DCOREUTILS_MULTICALL=ON`, all 107 utilities are compiled into one
// shared executable (`coreutils`) using `-Dmain=cu_main_<util>`. Invoking either:
//   - `coreutils <utility> [args...]`
//   - a symlink named `<utility>` or `g<utility>` pointing to `coreutils`
// dispatches in O(log N) via binary search over a constexpr table.

#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>

// Forward declarations of all 107 compiled utility entry points
#define CU_DECL(name) int cu_main_##name(int argc, char* argv[]);
CU_DECL(arch) CU_DECL(b2sum) CU_DECL(base32) CU_DECL(base64) CU_DECL(basename) CU_DECL(basenc)
CU_DECL(cat) CU_DECL(chcon) CU_DECL(chgrp) CU_DECL(chmod) CU_DECL(chown) CU_DECL(chroot)
CU_DECL(cksum) CU_DECL(comm) CU_DECL(cp) CU_DECL(csplit) CU_DECL(cut) CU_DECL(date)
CU_DECL(dd) CU_DECL(df) CU_DECL(dir) CU_DECL(dircolors) CU_DECL(dirname) CU_DECL(du)
CU_DECL(echo) CU_DECL(env) CU_DECL(expand) CU_DECL(expr) CU_DECL(factor) CU_DECL(false)
CU_DECL(fmt) CU_DECL(fold) CU_DECL(groups) CU_DECL(head) CU_DECL(hostid) CU_DECL(hostname)
CU_DECL(id) CU_DECL(install) CU_DECL(join) CU_DECL(kill) CU_DECL(link) CU_DECL(ln)
CU_DECL(logname) CU_DECL(ls) CU_DECL(md5sum) CU_DECL(mkdir) CU_DECL(mkfifo) CU_DECL(mknod)
CU_DECL(mktemp) CU_DECL(mv) CU_DECL(nice) CU_DECL(nl) CU_DECL(nohup) CU_DECL(nproc)
CU_DECL(numfmt) CU_DECL(od) CU_DECL(paste) CU_DECL(pathchk) CU_DECL(pinky) CU_DECL(pr)
CU_DECL(printenv) CU_DECL(printf) CU_DECL(ptx) CU_DECL(pwd) CU_DECL(readlink) CU_DECL(realpath)
CU_DECL(rm) CU_DECL(rmdir) CU_DECL(runcon) CU_DECL(seq) CU_DECL(sha1sum) CU_DECL(sha224sum)
CU_DECL(sha256sum) CU_DECL(sha384sum) CU_DECL(sha512sum) CU_DECL(shred) CU_DECL(shuf) CU_DECL(sleep)
CU_DECL(sort) CU_DECL(split) CU_DECL(stat) CU_DECL(stdbuf) CU_DECL(stty) CU_DECL(sum)
CU_DECL(sync) CU_DECL(tac) CU_DECL(tail) CU_DECL(tee) CU_DECL(test) CU_DECL(timeout)
CU_DECL(touch) CU_DECL(tr) CU_DECL(true) CU_DECL(truncate) CU_DECL(tsort) CU_DECL(tty)
CU_DECL(uname) CU_DECL(unexpand) CU_DECL(uniq) CU_DECL(unlink) CU_DECL(uptime) CU_DECL(users)
CU_DECL(vdir) CU_DECL(wc) CU_DECL(who) CU_DECL(whoami) CU_DECL(yes)
#undef CU_DECL

namespace {

using EntryFn = int (*)(int, char**);

struct Entry {
    std::string_view name;
    EntryFn fn;
};

#define CU_ENTRY(name) Entry{#name, &cu_main_##name}

// Sorted lexicographically for O(log N) std::ranges::lower_bound dispatch
constexpr std::array<Entry, 108> kUtilities = {{
    Entry{"[", &cu_main_test},
    CU_ENTRY(arch), CU_ENTRY(b2sum), CU_ENTRY(base32), CU_ENTRY(base64), CU_ENTRY(basename), CU_ENTRY(basenc),
    CU_ENTRY(cat), CU_ENTRY(chcon), CU_ENTRY(chgrp), CU_ENTRY(chmod), CU_ENTRY(chown), CU_ENTRY(chroot),
    CU_ENTRY(cksum), CU_ENTRY(comm), CU_ENTRY(cp), CU_ENTRY(csplit), CU_ENTRY(cut), CU_ENTRY(date),
    CU_ENTRY(dd), CU_ENTRY(df), CU_ENTRY(dir), CU_ENTRY(dircolors), CU_ENTRY(dirname), CU_ENTRY(du),
    CU_ENTRY(echo), CU_ENTRY(env), CU_ENTRY(expand), CU_ENTRY(expr), CU_ENTRY(factor), CU_ENTRY(false),
    CU_ENTRY(fmt), CU_ENTRY(fold), CU_ENTRY(groups), CU_ENTRY(head), CU_ENTRY(hostid), CU_ENTRY(hostname),
    CU_ENTRY(id), CU_ENTRY(install), CU_ENTRY(join), CU_ENTRY(kill), CU_ENTRY(link), CU_ENTRY(ln),
    CU_ENTRY(logname), CU_ENTRY(ls), CU_ENTRY(md5sum), CU_ENTRY(mkdir), CU_ENTRY(mkfifo), CU_ENTRY(mknod),
    CU_ENTRY(mktemp), CU_ENTRY(mv), CU_ENTRY(nice), CU_ENTRY(nl), CU_ENTRY(nohup), CU_ENTRY(nproc),
    CU_ENTRY(numfmt), CU_ENTRY(od), CU_ENTRY(paste), CU_ENTRY(pathchk), CU_ENTRY(pinky), CU_ENTRY(pr),
    CU_ENTRY(printenv), CU_ENTRY(printf), CU_ENTRY(ptx), CU_ENTRY(pwd), CU_ENTRY(readlink), CU_ENTRY(realpath),
    CU_ENTRY(rm), CU_ENTRY(rmdir), CU_ENTRY(runcon), CU_ENTRY(seq), CU_ENTRY(sha1sum), CU_ENTRY(sha224sum),
    CU_ENTRY(sha256sum), CU_ENTRY(sha384sum), CU_ENTRY(sha512sum), CU_ENTRY(shred), CU_ENTRY(shuf), CU_ENTRY(sleep),
    CU_ENTRY(sort), CU_ENTRY(split), CU_ENTRY(stat), CU_ENTRY(stdbuf), CU_ENTRY(stty), CU_ENTRY(sum),
    CU_ENTRY(sync), CU_ENTRY(tac), CU_ENTRY(tail), CU_ENTRY(tee), CU_ENTRY(test), CU_ENTRY(timeout),
    CU_ENTRY(touch), CU_ENTRY(tr), CU_ENTRY(true), CU_ENTRY(truncate), CU_ENTRY(tsort), CU_ENTRY(tty),
    CU_ENTRY(uname), CU_ENTRY(unexpand), CU_ENTRY(uniq), CU_ENTRY(unlink), CU_ENTRY(uptime), CU_ENTRY(users),
    CU_ENTRY(vdir), CU_ENTRY(wc), CU_ENTRY(who), CU_ENTRY(whoami), CU_ENTRY(yes),
}};

#undef CU_ENTRY

[[nodiscard]] EntryFn lookup(std::string_view name) noexcept {
    auto it = std::ranges::lower_bound(kUtilities, name, {}, &Entry::name);
    if (it != kUtilities.end() && it->name == name) return it->fn;
    return nullptr;
}

void print_help(std::string_view prog) {
    std::println("Usage: {} UTILITY [ARG]...", prog);
    std::println("   or: {} --list", prog);
    std::println("Multi-call C++26 binary containing all 107 GNU Core Utilities (+ '[').\n");
    std::println("      --list     list all built-in utilities");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    std::string invoked = (argc > 0 && argv[0]) ? std::filesystem::path(argv[0]).stem().string() : "coreutils";
    // Strip optional 'g' prefix if symlinked as gls, gsha256sum, etc.
    if (auto fn = lookup(invoked)) {
        return fn(argc, argv);
    }
    if (invoked.size() > 1 && invoked[0] == 'g') {
        if (auto fn = lookup(std::string_view(invoked).substr(1))) {
            return fn(argc, argv);
        }
    }

    if (argc < 2) {
        print_help(invoked);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view sub(argv[1]);
    if (sub == "--help" || sub == "-h") {
        print_help(invoked);
        return coreutils::exit_code::kSuccess;
    }
    if (sub == "--version" || sub == "-V") {
        coreutils::print_version("coreutils");
        return coreutils::exit_code::kSuccess;
    }
    if (sub == "--list") {
        for (const auto& e : kUtilities) {
            std::println("{}", e.name);
        }
        return coreutils::exit_code::kSuccess;
    }

    if (auto fn = lookup(sub)) {
        return fn(argc - 1, argv + 1);
    }

    coreutils::error_msg(invoked, "unknown utility '{}'", sub);
    coreutils::print_try_help(invoked);
    return coreutils::exit_code::kFailure;
}

// stty — change and print terminal line settings (POSIX termios + Win32 console).
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/ioctl.h>
#  include <termios.h>
#  include <unistd.h>
#endif

namespace {

#if !defined(_WIN32)
unsigned long baud_to_number(speed_t sp) noexcept {
    switch (sp) {
        case B0: return 0; case B300: return 300; case B1200: return 1200;
        case B2400: return 2400; case B4800: return 4800; case B9600: return 9600;
        case B19200: return 19200; case B38400: return 38400;
#ifdef B57600
        case B57600: return 57600;
#endif
#ifdef B115200
        case B115200: return 115200;
#endif
        default: return static_cast<unsigned long>(sp);
    }
}
#endif

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "stty");

    // Pre-check --help / --version before custom stty -flag operands (like -echo, -raw)
    if (argc == 2) {
        const std::string_view a1(argv[1]);
        if (a1 == "--help") {
            std::println("Usage: {} [-F DEVICE | --file=DEVICE] [SETTING]...", prog);
            std::println("  or:  {} [-F DEVICE | --file=DEVICE] [-a|--all]", prog);
            std::println("  or:  {} [-F DEVICE | --file=DEVICE] [-g|--save]", prog);
            std::println("Print or change terminal characteristics.\n");
            std::println("  -a, --all          print all current settings in human-readable form");
            std::println("  -g, --save         print all current settings in a stty-readable form");
            std::println("  -F, --file=DEVICE  open and use the specified DEVICE instead of stdin");
            std::println("      --help         display this help and exit");
            std::println("      --version      output version information and exit");
            return coreutils::exit_code::kSuccess;
        }
        if (a1 == "--version") {
            coreutils::print_version("stty");
            return coreutils::exit_code::kSuccess;
        }
    }

    bool show_all = false;
    bool show_save = false;
    std::string device_path;
    std::vector<std::string_view> settings;

    for (int i = 1; i < argc; ++i) {
        const std::string_view a(argv[i]);
        if (a == "-a" || a == "--all") show_all = true;
        else if (a == "-g" || a == "--save") show_save = true;
        else if (a == "-F" || a == "--file") {
            if (i + 1 >= argc) { coreutils::error_msg(prog, "option '{}' requires an argument", a); return coreutils::exit_code::kFailure; }
            device_path = argv[++i];
        } else if (a.starts_with("--file=")) {
            device_path = std::string(a.substr(7));
        } else if (a.starts_with("-F") && a.size() > 2) {
            device_path = std::string(a.substr(2));
        } else {
            settings.push_back(a);
        }
    }

#if defined(_WIN32)
    (void)device_path;
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) {
        coreutils::error_msg(prog, "'standard input': Inappropriate ioctl for device");
        return coreutils::exit_code::kFailure;
    }
    if (settings.empty()) {
        CONSOLE_SCREEN_BUFFER_INFO csbi{};
        int rows = 24, cols = 80;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
            cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        }
        if (show_save) {
            std::println("{:x}", mode);
        } else if (show_all) {
            std::println("speed 38400 baud; rows {}; columns {};", rows, cols);
            std::println("{}echo {}icanon {}isig",
                         (mode & ENABLE_ECHO_INPUT) ? "" : "-",
                         (mode & ENABLE_LINE_INPUT) ? "" : "-",
                         (mode & ENABLE_PROCESSED_INPUT) ? "" : "-");
        } else {
            std::println("speed 38400 baud; line = 0;");
        }
        return coreutils::exit_code::kSuccess;
    }
    bool modified = false;
    for (std::string_view s : settings) {
        if (s == "size") {
            CONSOLE_SCREEN_BUFFER_INFO csbi{};
            if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
                std::println("{} {}", csbi.srWindow.Bottom - csbi.srWindow.Top + 1,
                             csbi.srWindow.Right - csbi.srWindow.Left + 1);
            } else {
                std::println("24 80");
            }
        } else if (s == "speed") {
            std::println("38400");
        } else if (s == "echo") { mode |= ENABLE_ECHO_INPUT; modified = true; }
        else if (s == "-echo") { mode &= ~ENABLE_ECHO_INPUT; modified = true; }
        else if (s == "icanon") { mode |= ENABLE_LINE_INPUT; modified = true; }
        else if (s == "-icanon") { mode &= ~ENABLE_LINE_INPUT; modified = true; }
        else if (s == "isig") { mode |= ENABLE_PROCESSED_INPUT; modified = true; }
        else if (s == "-isig") { mode &= ~ENABLE_PROCESSED_INPUT; modified = true; }
        else if (s == "raw") { mode &= ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT); modified = true; }
        else if (s == "cooked" || s == "-raw" || s == "sane") { mode |= (ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT); modified = true; }
        else { coreutils::error_msg(prog, "invalid argument '{}'", s); return coreutils::exit_code::kFailure; }
    }
    if (modified && !SetConsoleMode(h, mode)) {
        coreutils::error_msg(prog, "unable to perform all requested operations");
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
#else
    int fd = STDIN_FILENO;
    bool close_fd = false;
    if (!device_path.empty()) {
        fd = ::open(device_path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) {
            coreutils::error_msg(prog, "{}: {}", device_path, coreutils::io::errno_message(errno));
            return coreutils::exit_code::kFailure;
        }
        close_fd = true;
    }
    auto cleanup = [&]() { if (close_fd && fd >= 0) ::close(fd); };

    struct termios tio{};
    if (::tcgetattr(fd, &tio) != 0) {
        coreutils::error_msg(prog, "'{}': {}", device_path.empty() ? "standard input" : device_path,
                             coreutils::io::errno_message(errno));
        cleanup();
        return coreutils::exit_code::kFailure;
    }

    if (settings.empty()) {
        struct winsize ws{};
        (void)::ioctl(fd, TIOCGWINSZ, &ws);
        const unsigned long baud = baud_to_number(::cfgetospeed(&tio));
        if (show_save) {
            std::println("{:x}:{:x}:{:x}:{:x}",
                         static_cast<unsigned long>(tio.c_iflag),
                         static_cast<unsigned long>(tio.c_oflag),
                         static_cast<unsigned long>(tio.c_cflag),
                         static_cast<unsigned long>(tio.c_lflag));
        } else if (show_all) {
            std::println("speed {} baud; rows {}; columns {};", baud, ws.ws_row, ws.ws_col);
            std::println("{}isig {}icanon {}echo {}echoe {}echok {}iexten",
                         (tio.c_lflag & ISIG) ? "" : "-",
                         (tio.c_lflag & ICANON) ? "" : "-",
                         (tio.c_lflag & ECHO) ? "" : "-",
                         (tio.c_lflag & ECHOE) ? "" : "-",
                         (tio.c_lflag & ECHOK) ? "" : "-",
                         (tio.c_lflag & IEXTEN) ? "" : "-");
        } else {
            std::println("speed {} baud;", baud);
        }
        cleanup();
        return coreutils::exit_code::kSuccess;
    }

    bool modified = false;
    for (std::string_view s : settings) {
        if (s == "size") {
            struct winsize ws{};
            if (::ioctl(fd, TIOCGWINSZ, &ws) == 0) std::println("{} {}", ws.ws_row, ws.ws_col);
            else std::println("0 0");
        } else if (s == "speed") {
            std::println("{}", baud_to_number(::cfgetospeed(&tio)));
        } else if (s == "echo") { tio.c_lflag |= ECHO; modified = true; }
        else if (s == "-echo") { tio.c_lflag &= ~static_cast<tcflag_t>(ECHO); modified = true; }
        else if (s == "icanon") { tio.c_lflag |= ICANON; modified = true; }
        else if (s == "-icanon") { tio.c_lflag &= ~static_cast<tcflag_t>(ICANON); modified = true; }
        else if (s == "isig") { tio.c_lflag |= ISIG; modified = true; }
        else if (s == "-isig") { tio.c_lflag &= ~static_cast<tcflag_t>(ISIG); modified = true; }
        else if (s == "raw") { ::cfmakeraw(&tio); modified = true; }
        else if (s == "cooked" || s == "-raw" || s == "sane") {
            tio.c_iflag |= (ICRNL | IXON);
            tio.c_oflag |= OPOST;
            tio.c_lflag |= (ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN);
            modified = true;
        } else {
            coreutils::error_msg(prog, "invalid argument '{}'", s);
            cleanup();
            return coreutils::exit_code::kFailure;
        }
    }
    if (modified && ::tcsetattr(fd, TCSADRAIN, &tio) != 0) {
        coreutils::error_msg(prog, "'{}': {}", device_path.empty() ? "standard input" : device_path,
                             coreutils::io::errno_message(errno));
        cleanup();
        return coreutils::exit_code::kFailure;
    }
    cleanup();
    return coreutils::exit_code::kSuccess;
#endif
}

// ============================================================================
// df - report file system space usage
// ============================================================================
//
// Utility overview:
//   Displays total, used, and available disk space (or inode counts) for
//   mounted file systems or the file systems containing specified paths.
//   Supports GNU Coreutils formatting options (-h, -H, -B, -k, -P, -T, -i,
//   --output, --total) and mount filtering (-a, -l, -t, -x).
//
// Key C++26 concepts & design:
//   - std::expected for clean error propagation without exceptions.
//   - std::ranges & std::string_view for zero-allocation filtering and parsing.
//   - Dynamic width column alignment with std::format("{:<{}}") / std::println.
//   - Cross-platform mount discovery via coreutils::platform::get_mounts and
//     coreutils::platform::get_mount_for_path (macOS statfs, Linux statvfs +
//     /proc/mounts, Windows GetDiskFreeSpaceExA).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

enum class OutputField {
    Source,
    FsType,
    ITotal,
    IUsed,
    IAvail,
    IPcent,
    Size,
    Used,
    Avail,
    Pcent,
    File,
    Target,
};

struct FieldMeta {
    OutputField field;
    std::string_view name;
    std::string_view default_header;
    bool right_align;
};

constexpr std::array<FieldMeta, 12> kFieldTable = {{
    {OutputField::Source, "source", "Filesystem", false},
    {OutputField::FsType, "fstype", "Type", false},
    {OutputField::ITotal, "itotal", "Inodes", true},
    {OutputField::IUsed,  "iused",  "IUsed", true},
    {OutputField::IAvail, "iavail", "IFree", true},
    {OutputField::IPcent, "ipcent", "IUse%", true},
    {OutputField::Size,   "size",   "1K-blocks", true},
    {OutputField::Used,   "used",   "Used", true},
    {OutputField::Avail,  "avail",  "Avail", true},
    {OutputField::Pcent,  "pcent",  "Use%", true},
    {OutputField::File,   "file",   "File", false},
    {OutputField::Target, "target", "Mounted on", false},
}};

constexpr const FieldMeta& field_meta(OutputField f) noexcept {
    return kFieldTable[static_cast<std::size_t>(f)];
}

std::optional<OutputField> parse_field_name(std::string_view name) noexcept {
    for (const auto& m : kFieldTable) {
        if (m.name == name) return m.field;
    }
    return std::nullopt;
}

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptTotal,
    kOptOutput,
};

constexpr std::array<coreutils::args::OptionSpec, 15> kOptionSpecs = {{
    {'a', "all",            coreutils::args::ArgRequirement::None,     'a'},
    {'B', "block-size",     coreutils::args::ArgRequirement::Required, 'B'},
    {'h', "human-readable", coreutils::args::ArgRequirement::None,     'h'},
    {'H', "si",             coreutils::args::ArgRequirement::None,     'H'},
    {'i', "inodes",         coreutils::args::ArgRequirement::None,     'i'},
    {'k', "",               coreutils::args::ArgRequirement::None,     'k'},
    {'l', "local",          coreutils::args::ArgRequirement::None,     'l'},
    {'P', "portability",    coreutils::args::ArgRequirement::None,     'P'},
    {'T', "print-type",     coreutils::args::ArgRequirement::None,     'T'},
    {'t', "type",           coreutils::args::ArgRequirement::Required, 't'},
    {'x', "exclude-type",   coreutils::args::ArgRequirement::Required, 'x'},
    {'\0', "total",         coreutils::args::ArgRequirement::None,     kOptTotal},
    {'\0', "output",        coreutils::args::ArgRequirement::Optional, kOptOutput},
    {'\0', "help",          coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",       coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Show information about the file system on which each FILE resides,");
    std::println("or all file systems by default.");
    std::println("");
    std::println("  -a, --all             include pseudo, duplicate, inaccessible file systems");
    std::println("  -B, --block-size=SIZE scale sizes by SIZE before printing them");
    std::println("  -h, --human-readable  print sizes in powers of 1024 (e.g., 1023M)");
    std::println("  -H, --si              print sizes in powers of 1000 (e.g., 1.1G)");
    std::println("  -i, --inodes          list inode information instead of block usage");
    std::println("  -k                    like --block-size=1K");
    std::println("  -l, --local           limit listing to local file systems");
    std::println("  -P, --portability     use the POSIX output format");
    std::println("  -T, --print-type      print file system type");
    std::println("  -t, --type=TYPE       limit listing to file systems of type TYPE");
    std::println("      --total           elide all entries insignificant to available space,");
    std::println("                          and produce a grand total");
    std::println("  -x, --exclude-type=TYPE  limit listing to file systems not of type TYPE");
    std::println("      --output[=FIELD_LIST]  use the output format defined by FIELD_LIST,");
    std::println("                          or print all fields if FIELD_LIST is omitted");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
    std::println("");
    std::println("FIELD_LIST is a comma-separated list of columns to be included.");
    std::println("Valid field names are: 'source', 'fstype', 'itotal', 'iused', 'iavail',");
    std::println("'ipcent', 'size', 'used', 'avail', 'pcent', 'file' and 'target'.");
}

bool is_pseudo_fs(const coreutils::platform::MountInfo& m) noexcept {
    static constexpr std::array<std::string_view, 21> kPseudoTypes = {
        "autofs", "binfmt_misc", "cgroup", "cgroup2", "configfs", "debugfs",
        "devfs", "devpts", "fdescfs", "fusectl", "hugetlbfs", "map", "mqueue",
        "nullfs", "proc", "procfs", "pstore", "securityfs", "sysfs", "tracefs",
        "volfs"
    };
    if (m.total_bytes == 0 && m.total_inodes == 0) return true;
    return std::ranges::find(kPseudoTypes, m.fs_type) != kPseudoTypes.end();
}

bool is_remote_fs(const coreutils::platform::MountInfo& m) noexcept {
    static constexpr std::array<std::string_view, 15> kRemoteTypes = {
        "afs", "afpfs", "ceph", "cifs", "fuse.sshfs", "glusterfs", "lustre",
        "ncpfs", "nfs", "nfs4", "smb", "smbfs", "webdav", "9p", "davfs"
    };
    if (std::ranges::find(kRemoteTypes, m.fs_type) != kRemoteTypes.end()) {
        return true;
    }
    if (m.filesystem.starts_with("//")) return true;
    // Detect host:/path style NFS mounts while ignoring Windows drive letters like C:\.
    const std::size_t colon = m.filesystem.find(':');
    if (colon != std::string::npos && colon > 1) return true;
    return false;
}

std::string format_percent(std::uint64_t used, std::uint64_t denominator) {
    if (denominator == 0) return "-";
    if (used == 0) return "0%";
    // GNU df rounds percentage UP to the next integer.
    const double pct = (static_cast<double>(used) * 100.0) / static_cast<double>(denominator);
    const auto rounded = static_cast<std::uint64_t>(std::ceil(pct - 1e-9));
    return std::format("{}%", rounded);
}

enum class ScaleMode {
    BlockSize,
    HumanBinary,
    HumanSi,
};

struct DfConfig {
    bool all = false;
    bool inodes = false;
    bool local_only = false;
    bool posix_portability = false;
    bool print_type = false;
    bool show_total = false;
    bool explicit_output = false;
    ScaleMode scale_mode = ScaleMode::BlockSize;
    std::uint64_t block_size = 1024;
    std::string block_label = "1K";
    std::vector<std::string> include_types;
    std::vector<std::string> exclude_types;
    std::vector<OutputField> fields;
};

std::string format_block_header(const DfConfig& cfg) {
    if (cfg.scale_mode == ScaleMode::HumanBinary || cfg.scale_mode == ScaleMode::HumanSi) {
        return "Size";
    }
    if (cfg.posix_portability) {
        return std::format("{}-blocks", cfg.block_size);
    }
    return std::format("{}-blocks", cfg.block_label);
}

std::string format_block_value(std::uint64_t bytes, const DfConfig& cfg) {
    if (cfg.scale_mode == ScaleMode::HumanBinary) {
        return coreutils::human::format_size(bytes, {.si = false, .round_up = true});
    }
    if (cfg.scale_mode == ScaleMode::HumanSi) {
        return coreutils::human::format_size(bytes, {.si = true, .round_up = true});
    }
    return std::to_string(coreutils::human::scale_blocks(bytes, cfg.block_size, true));
}

std::string format_inode_value(std::uint64_t count, const DfConfig& cfg) {
    if (cfg.scale_mode == ScaleMode::HumanBinary) {
        return coreutils::human::format_size(count, {.si = false, .round_up = true});
    }
    if (cfg.scale_mode == ScaleMode::HumanSi) {
        return coreutils::human::format_size(count, {.si = true, .round_up = true});
    }
    return std::to_string(count);
}

struct RowData {
    coreutils::platform::MountInfo mount;
    std::string requested_file = "-";
};

std::expected<std::pair<std::uint64_t, std::string>, std::string>
parse_block_size_spec(std::string_view spec) {
    if (spec.empty()) {
        return std::unexpected("invalid --block-size argument ''");
    }
    // GNU allows bare suffixes like -BM or -BK meaning 1M / 1K.
    std::string normalized;
    if (!std::isdigit(static_cast<unsigned char>(spec[0])) && spec[0] != '+') {
        normalized = "1";
        normalized.append(spec);
    } else {
        normalized.assign(spec);
    }
    auto val = coreutils::parse::parse_size(normalized);
    if (!val || *val == 0) {
        return std::unexpected(std::format("invalid --block-size argument '{}'", spec));
    }
    return std::pair{*val, std::string(normalized)};
}

std::expected<std::vector<OutputField>, std::string>
parse_output_fields(std::string_view list) {
    std::vector<OutputField> fields;
    std::unordered_set<int> seen;
    std::size_t pos = 0;
    while (pos <= list.size()) {
        std::size_t comma = list.find(',', pos);
        if (comma == std::string_view::npos) comma = list.size();
        const std::string_view token = list.substr(pos, comma - pos);
        auto f = parse_field_name(token);
        if (!f) {
            return std::unexpected(std::format("option --output: field '{}' unknown", token));
        }
        if (!seen.insert(static_cast<int>(*f)).second) {
            return std::unexpected(std::format("option --output: field '{}' used more than once", token));
        }
        fields.push_back(*f);
        if (comma == list.size()) break;
        pos = comma + 1;
    }
    if (fields.empty()) {
        return std::unexpected("option --output: empty field list");
    }
    return fields;
}

std::string header_for_field(OutputField f, const DfConfig& cfg) {
    switch (f) {
        case OutputField::Size:
            return format_block_header(cfg);
        case OutputField::Avail:
            return (cfg.posix_portability || cfg.scale_mode == ScaleMode::BlockSize) && !cfg.explicit_output
                       ? "Available"
                       : "Avail";
        case OutputField::Pcent:
            return cfg.posix_portability ? "Capacity" : "Use%";
        default:
            return std::string(field_meta(f).default_header);
    }
}

std::string value_for_field(OutputField f, const RowData& row, const DfConfig& cfg) {
    const auto& m = row.mount;
    switch (f) {
        case OutputField::Source: return m.filesystem.empty() ? "-" : m.filesystem;
        case OutputField::FsType: return m.fs_type.empty() ? "-" : m.fs_type;
        case OutputField::ITotal: return m.total_inodes == 0 ? "-" : format_inode_value(m.total_inodes, cfg);
        case OutputField::IUsed:  return m.total_inodes == 0 ? "-" : format_inode_value(m.used_inodes, cfg);
        case OutputField::IAvail: return m.total_inodes == 0 ? "-" : format_inode_value(m.free_inodes, cfg);
        case OutputField::IPcent: return format_percent(m.used_inodes, m.total_inodes);
        case OutputField::Size:   return format_block_value(m.total_bytes, cfg);
        case OutputField::Used:   return format_block_value(m.used_bytes, cfg);
        case OutputField::Avail:  return format_block_value(m.available_bytes, cfg);
        case OutputField::Pcent: {
            const std::uint64_t nonroot_total = m.used_bytes + m.available_bytes;
            return format_percent(m.used_bytes, nonroot_total);
        }
        case OutputField::File:   return row.requested_file;
        case OutputField::Target: return m.mount_point.empty() ? "-" : m.mount_point;
    }
    return "-";
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "df");

    auto parsed = coreutils::args::parse(argc, argv, kOptionSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("df");
        return coreutils::exit_code::kSuccess;
    }

    DfConfig cfg;
    if (coreutils::platform::get_env_var("POSIXLY_CORRECT").has_value()) {
        cfg.block_size = 512;
        cfg.block_label = "512";
    }

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': cfg.all = true; break;
            case 'B': {
                auto bs = parse_block_size_spec(*opt.value);
                if (!bs) {
                    coreutils::error_msg(prog, "{}", bs.error());
                    return coreutils::exit_code::kFailure;
                }
                cfg.block_size = bs->first;
                cfg.block_label = bs->second;
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            }
            case 'h': cfg.scale_mode = ScaleMode::HumanBinary; break;
            case 'H': cfg.scale_mode = ScaleMode::HumanSi; break;
            case 'i': cfg.inodes = true; break;
            case 'k':
                cfg.block_size = 1024;
                cfg.block_label = "1K";
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            case 'l': cfg.local_only = true; break;
            case 'P': cfg.posix_portability = true; break;
            case 'T': cfg.print_type = true; break;
            case 't': cfg.include_types.push_back(*opt.value); break;
            case 'x': cfg.exclude_types.push_back(*opt.value); break;
            case kOptTotal: cfg.show_total = true; break;
            case kOptOutput:
                cfg.explicit_output = true;
                if (opt.value) {
                    auto f = parse_output_fields(*opt.value);
                    if (!f) {
                        coreutils::error_msg(prog, "{}", f.error());
                        coreutils::print_try_help(prog);
                        return coreutils::exit_code::kFailure;
                    }
                    cfg.fields = std::move(*f);
                } else {
                    cfg.fields.clear();
                    for (const auto& m : kFieldTable) cfg.fields.push_back(m.field);
                }
                break;
            default: break;
        }
    }

    if (cfg.explicit_output && (cfg.inodes || cfg.posix_portability || cfg.print_type)) {
        coreutils::error_msg(prog, "options -i, -P, and -T are mutually exclusive with --output");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (!cfg.explicit_output) {
        cfg.fields.push_back(OutputField::Source);
        if (cfg.print_type) cfg.fields.push_back(OutputField::FsType);
        if (cfg.inodes) {
            cfg.fields.push_back(OutputField::ITotal);
            cfg.fields.push_back(OutputField::IUsed);
            cfg.fields.push_back(OutputField::IAvail);
            cfg.fields.push_back(OutputField::IPcent);
        } else {
            cfg.fields.push_back(OutputField::Size);
            cfg.fields.push_back(OutputField::Used);
            cfg.fields.push_back(OutputField::Avail);
            cfg.fields.push_back(OutputField::Pcent);
        }
        cfg.fields.push_back(OutputField::Target);
    }

    auto matches_filters = [&](const coreutils::platform::MountInfo& m, bool from_operand) -> bool {
        if (!from_operand && !cfg.all && is_pseudo_fs(m)) return false;
        if (cfg.local_only && is_remote_fs(m)) return false;
        if (!cfg.include_types.empty() &&
            std::ranges::find(cfg.include_types, m.fs_type) == cfg.include_types.end()) {
            return false;
        }
        if (!cfg.exclude_types.empty() &&
            std::ranges::find(cfg.exclude_types, m.fs_type) != cfg.exclude_types.end()) {
            return false;
        }
        return true;
    };

    int exit_status = coreutils::exit_code::kSuccess;
    std::vector<RowData> rows;

    if (parsed->operands.empty()) {
        auto mounts = coreutils::platform::get_mounts();
        if (!mounts) {
            coreutils::error_msg(prog, "cannot read table of mounted file systems: {}", mounts.error());
            return coreutils::exit_code::kFailure;
        }

        std::unordered_set<std::string> seen_devices;
        for (auto& m : *mounts) {
            if (!matches_filters(m, false)) continue;
            if (!cfg.all && !m.filesystem.empty() && m.filesystem != "none") {
                if (!seen_devices.insert(m.filesystem).second) continue;
            }
            rows.push_back(RowData{.mount = std::move(m), .requested_file = "-"});
        }
    } else {
        for (const auto& operand : parsed->operands) {
            auto m = coreutils::platform::get_mount_for_path(operand);
            if (!m) {
                coreutils::error_msg(prog, "{}", m.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            if (!matches_filters(*m, true)) continue;
            rows.push_back(RowData{.mount = std::move(*m), .requested_file = operand});
        }
    }

    if (rows.empty() && parsed->operands.empty()) {
        coreutils::error_msg(prog, "no file systems processed");
        return coreutils::exit_code::kFailure;
    }

    if (rows.empty()) {
        return exit_status;
    }

    if (cfg.show_total) {
        RowData total_row{};
        total_row.mount.filesystem = "total";
        total_row.mount.fs_type = "-";
        total_row.mount.mount_point = "-";
        total_row.requested_file = "-";
        for (const auto& r : rows) {
            total_row.mount.total_bytes += r.mount.total_bytes;
            total_row.mount.used_bytes += r.mount.used_bytes;
            total_row.mount.available_bytes += r.mount.available_bytes;
            total_row.mount.total_inodes += r.mount.total_inodes;
            total_row.mount.used_inodes += r.mount.used_inodes;
            total_row.mount.free_inodes += r.mount.free_inodes;
        }
        rows.push_back(std::move(total_row));
    }

    // Build table cells and compute dynamic column widths.
    const std::size_t ncols = cfg.fields.size();
    std::vector<std::string> headers;
    headers.reserve(ncols);
    std::vector<std::size_t> widths(ncols, 0);

    for (std::size_t c = 0; c < ncols; ++c) {
        headers.push_back(header_for_field(cfg.fields[c], cfg));
        widths[c] = headers[c].size();
    }

    std::vector<std::vector<std::string>> table;
    table.reserve(rows.size());
    for (const auto& r : rows) {
        std::vector<std::string> cells;
        cells.reserve(ncols);
        for (std::size_t c = 0; c < ncols; ++c) {
            std::string val = value_for_field(cfg.fields[c], r, cfg);
            widths[c] = std::max(widths[c], val.size());
            cells.push_back(std::move(val));
        }
        table.push_back(std::move(cells));
    }

    auto print_row = [&](const std::vector<std::string>& cells) {
        for (std::size_t c = 0; c < ncols; ++c) {
            if (c > 0) std::print(" ");
            const bool is_last = (c + 1 == ncols);
            const bool right = field_meta(cfg.fields[c]).right_align;
            if (is_last && !right) {
                std::print("{}", cells[c]);
            } else if (right) {
                std::print("{:>{}}", cells[c], widths[c]);
            } else {
                std::print("{:<{}}", cells[c], widths[c]);
            }
        }
        std::println("");
    };

    print_row(headers);
    for (const auto& cells : table) {
        print_row(cells);
    }

    return exit_status;
}

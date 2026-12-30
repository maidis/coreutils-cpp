// tsort.cpp - Perform topological sort
//
// Modern C++26 implementation of GNU `tsort`.
//
// Key C++26 & design concepts demonstrated:
// - Kahn's algorithm on a compact integer-indexed directed graph (`std::vector` adjacency
//   lists + `std::unordered_map` interning) for O(V + E) topological ordering.
// - Deterministic cycle detection and reporting to `stderr` matching GNU `tsort`,
//   breaking each detected cycle and continuing until every node is emitted (exiting 1
//   if any cycle was encountered, 0 otherwise).
// - High-throughput 64 KiB buffered streaming tokenizer.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <expected>
#include <print>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "tsort";

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION] [FILE]", prog);
    std::println("Write totally ordered list consistent with the partial ordering in FILE.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

struct Node {
    std::string name;
    std::vector<std::size_t> adj;
    std::size_t in_degree = 0;
    bool emitted = false;
};

class DiGraph {
public:
    std::size_t intern(std::string_view name) {
        auto it = index_.find(name);
        if (it != index_.end()) return it->second;
        const std::size_t id = nodes_.size();
        nodes_.push_back(Node{std::string(name), {}, 0, false});
        index_.emplace(nodes_.back().name, id);
        return id;
    }

    void add_edge(std::size_t u, std::size_t v) {
        if (u == v) return; // Self-loops are ignored by POSIX/GNU tsort
        nodes_[u].adj.push_back(v);
        ++nodes_[v].in_degree;
    }

    [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }
    [[nodiscard]] Node& node(std::size_t id) noexcept { return nodes_[id]; }
    [[nodiscard]] const Node& node(std::size_t id) const noexcept { return nodes_[id]; }

    // Find a directed cycle among remaining unemitted nodes via DFS.
    // Returns the sequence of node indices forming the cycle (first -> ... -> last -> first).
    [[nodiscard]] std::vector<std::size_t> find_cycle() const {
        // 0 = unvisited, 1 = on current DFS stack, 2 = fully explored
        std::vector<std::uint8_t> color(nodes_.size(), 0);
        std::vector<std::size_t> parent(nodes_.size(), static_cast<std::size_t>(-1));
        std::vector<std::size_t> stack_nodes;
        std::vector<std::size_t> stack_edge_idx;

        for (std::size_t start = 0; start < nodes_.size(); ++start) {
            if (nodes_[start].emitted || color[start] != 0) continue;

            color[start] = 1;
            stack_nodes.clear();
            stack_edge_idx.clear();
            stack_nodes.push_back(start);
            stack_edge_idx.push_back(0);

            while (!stack_nodes.empty()) {
                const std::size_t u = stack_nodes.back();
                std::size_t& ei = stack_edge_idx.back();

                if (ei < nodes_[u].adj.size()) {
                    const std::size_t v = nodes_[u].adj[ei++];
                    if (nodes_[v].emitted) continue;
                    if (color[v] == 1) {
                        // Back-edge u -> v found: reconstruct cycle v -> ... -> u
                        std::vector<std::size_t> cycle;
                        std::size_t pos = stack_nodes.size();
                        while (pos > 0 && stack_nodes[pos - 1] != v) --pos;
                        for (std::size_t k = (pos > 0 ? pos - 1 : 0); k < stack_nodes.size(); ++k) {
                            cycle.push_back(stack_nodes[k]);
                        }
                        return cycle;
                    }
                    if (color[v] == 0) {
                        color[v] = 1;
                        parent[v] = u;
                        stack_nodes.push_back(v);
                        stack_edge_idx.push_back(0);
                    }
                } else {
                    color[u] = 2;
                    stack_nodes.pop_back();
                    stack_edge_idx.pop_back();
                }
            }
        }
        return {};
    }

    // Remove one edge u -> v to break a cycle, decrementing v's in-degree.
    bool remove_one_edge(std::size_t u, std::size_t v) {
        auto& adj = nodes_[u].adj;
        for (std::size_t i = 0; i < adj.size(); ++i) {
            if (adj[i] == v) {
                adj[i] = adj.back();
                adj.pop_back();
                if (nodes_[v].in_degree > 0) --nodes_[v].in_degree;
                return true;
            }
        }
        return false;
    }

private:
    struct TransparentHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }
    };

    std::vector<Node> nodes_;
    // Note: keys are std::string copies to avoid dangling string_view on vector reallocation
    std::unordered_map<std::string, std::size_t, TransparentHash, std::equal_to<>> index_;
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 2> kSpecs = {{
        {'\0', "help",    coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version(kProgramFallback);
        return coreutils::exit_code::kSuccess;
    }

    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view path = parsed->operands.empty() ? "-" : std::string_view(parsed->operands[0]);
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) {
        coreutils::error_msg(prog, "{}", fp.error());
        return coreutils::exit_code::kFailure;
    }

    DiGraph graph;
    std::string token;
    bool have_first = false;
    std::size_t first_id = 0;

    auto consume_token = [&]() {
        const std::size_t id = graph.intern(token);
        if (!have_first) {
            first_id = id;
            have_first = true;
        } else {
            graph.add_edge(first_id, id);
            have_first = false;
        }
        token.clear();
    };

    char buf[coreutils::io::kBufferSize];
    while (true) {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), fp->get());
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char ch = static_cast<unsigned char>(buf[i]);
            if (std::isspace(ch)) {
                if (!token.empty()) consume_token();
            } else {
                token.push_back(static_cast<char>(ch));
            }
        }
        if (n < sizeof(buf)) {
            if (std::ferror(fp->get())) {
                coreutils::error_msg(prog, "{}: read error", path);
                return coreutils::exit_code::kFailure;
            }
            break;
        }
    }
    if (!token.empty()) consume_token();

    if (have_first) {
        coreutils::error_msg(prog, "{}: input contains an odd number of tokens", path);
        return coreutils::exit_code::kFailure;
    }

    // Kahn's algorithm with deterministic cycle breaking
    std::deque<std::size_t> ready;
    for (std::size_t i = 0; i < graph.size(); ++i) {
        if (graph.node(i).in_degree == 0) {
            ready.push_back(i);
        }
    }

    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);
    auto flush_out = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto w = coreutils::io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
        return true;
    };

    std::size_t remaining = graph.size();
    bool saw_cycle = false;

    while (remaining > 0) {
        while (!ready.empty()) {
            const std::size_t u = ready.front();
            ready.pop_front();
            if (graph.node(u).emitted) continue;

            graph.node(u).emitted = true;
            --remaining;

            const std::string& name = graph.node(u).name;
            if (out_buf.size() + name.size() + 1 > coreutils::io::kBufferSize) {
                if (!flush_out()) return coreutils::exit_code::kFailure;
            }
            out_buf.append(name);
            out_buf.push_back('\n');

            for (std::size_t v : graph.node(u).adj) {
                if (!graph.node(v).emitted && graph.node(v).in_degree > 0) {
                    --graph.node(v).in_degree;
                    if (graph.node(v).in_degree == 0) {
                        ready.push_back(v);
                    }
                }
            }
        }

        if (remaining == 0) break;

        // Every remaining node has in_degree > 0 -> there is at least one cycle.
        saw_cycle = true;
        std::vector<std::size_t> cycle = graph.find_cycle();
        if (cycle.empty()) {
            // Fallback: pick first remaining node and zero its in-degree
            for (std::size_t i = 0; i < graph.size(); ++i) {
                if (!graph.node(i).emitted) {
                    graph.node(i).in_degree = 0;
                    ready.push_back(i);
                    break;
                }
            }
            continue;
        }

        coreutils::error_msg(prog, "{}: input contains a loop:", path);
        for (std::size_t id : cycle) {
            coreutils::error_msg(prog, "{}", graph.node(id).name);
        }

        // Break the cycle by removing the closing back-edge (last -> first)
        const std::size_t last = cycle.back();
        const std::size_t first = cycle.front();
        graph.remove_one_edge(last, first);
        if (graph.node(first).in_degree == 0) {
            ready.push_back(first);
        }
    }

    if (!flush_out()) return coreutils::exit_code::kFailure;
    return saw_cycle ? coreutils::exit_code::kFailure : coreutils::exit_code::kSuccess;
}

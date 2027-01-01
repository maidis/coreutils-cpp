// tsort — perform topological sort on directed graph edge pairs.
// C++26 showcase: Kahn's algorithm with std::unordered_map, std::deque, cycle detection.

#include <deque>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: tsort [FILE]\nWrite totally ordered list consistent with partial ordering in FILE.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("tsort (coreutils-cpp C++26)"); return 0; }

    std::size_t arg_idx = 1;
    if (argc >= 2 && std::string_view(args[1]) == "--") {
        arg_idx = 2;
    } else if (argc >= 2 && std::string_view(args[1]).size() > 1 && std::string_view(args[1])[0] == '-') {
        std::println(stderr, "tsort: unrecognized option '{}'", args[1]);
        return 1;
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (arg_idx < args.size() && std::string_view(args[arg_idx]) != "-") {
        fin.open(args[arg_idx]);
        if (!fin) { std::println(stderr, "tsort: {}: No such file", args[arg_idx]); return 1; }
        in = &fin;
    }

    std::vector<std::string> tokens;
    for (std::string tok; *in >> tok;) tokens.push_back(std::move(tok));
    if (tokens.size() % 2 != 0) {
        std::println(stderr, "tsort: input contains an odd number of tokens");
        return 1;
    }

    std::vector<std::string> nodes;
    std::unordered_map<std::string, std::size_t> id_of;
    auto intern = [&](const std::string& name) -> std::size_t {
        if (auto it = id_of.find(name); it != id_of.end()) return it->second;
        const std::size_t id = nodes.size();
        nodes.push_back(name);
        id_of.emplace(name, id);
        return id;
    };

    std::vector<std::vector<std::size_t>> adj;
    std::vector<std::size_t> indegree;
    for (std::size_t i = 0; i < tokens.size(); i += 2) {
        const std::size_t u = intern(tokens[i]);
        const std::size_t v = intern(tokens[i + 1]);
        if (adj.size() < nodes.size()) {
            adj.resize(nodes.size());
            indegree.resize(nodes.size(), 0);
        }
        if (u != v) {
            adj[u].push_back(v);
            ++indegree[v];
        }
    }

    std::deque<std::size_t> ready;
    std::vector<bool> emitted(nodes.size(), false);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (indegree[i] == 0) ready.push_back(i);
    }

    int status = 0;
    std::size_t emitted_count = 0;
    while (emitted_count < nodes.size()) {
        if (ready.empty()) {
            status = 1;
            std::println(stderr, "tsort: input contains a loop");
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (!emitted[i]) { ready.push_back(i); break; }
            }
        }
        const std::size_t u = ready.front();
        ready.pop_front();
        if (emitted[u]) continue;
        emitted[u] = true;
        ++emitted_count;
        std::println("{}", nodes[u]);
        for (std::size_t v : adj[u]) {
            if (!emitted[v] && --indegree[v] == 0) ready.push_back(v);
        }
    }
    return status;
}

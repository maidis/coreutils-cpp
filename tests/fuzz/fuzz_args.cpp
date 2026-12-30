// LibFuzzer target for coreutils::args::parse
#include "coreutils/args.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;

    static constexpr std::array<coreutils::args::OptionSpec, 6> kSpecs = {{
        {'a', "all",    coreutils::args::ArgRequirement::None,     'a'},
        {'b', "bytes",  coreutils::args::ArgRequirement::Required, 'b'},
        {'c', "color",  coreutils::args::ArgRequirement::Optional, 'c'},
        {'n', "number", coreutils::args::ArgRequirement::Required, 'n'},
        {'v', "verbose",coreutils::args::ArgRequirement::None,     'v'},
        {'\0',"long-opt", coreutils::args::ArgRequirement::Optional, 1000},
    }};

    // Split fuzz input on NUL bytes into argv tokens
    std::vector<std::string> storage;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= size && storage.size() < 64; ++i) {
        if (i == size || data[i] == 0) {
            storage.emplace_back(reinterpret_cast<const char*>(data + start), i - start);
            start = i + 1;
        }
    }
    std::vector<std::string_view> views;
    views.reserve(storage.size());
    for (const auto& s : storage) views.emplace_back(s);

    coreutils::args::ParseConfig cfg{};
    cfg.stop_at_first_operand = (data[0] & 1U) != 0;
    cfg.allow_abbreviated_long = (data[0] & 2U) != 0;

    auto res = coreutils::args::parse(views, kSpecs, cfg);
    if (res) {
        (void)res->has('a');
        (void)res->last_value('b');
        (void)res->last_value_id(1000);
    }
    return 0;
}

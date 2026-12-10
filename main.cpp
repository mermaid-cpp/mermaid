// SPDX-FileCopyrightText: 2024-2026 mermaid-cpp contributors <https://github.com/mermaid-cpp/mermaid>
//
// SPDX-License-Identifier: MIT

#include <mermaid/mermaid.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <type_traits>
#include <vector>

#include <assert.h>


namespace fs = std::filesystem;

std::vector<char> load_ttf_file(const fs::path &p) {
	std::ifstream font(p.generic_string().c_str(), std::ios::binary);
	if (!font) {
		return {};
	}
	auto sz = fs::file_size(p);
	std::vector<char> vec(sz);
	font.read(vec.data(), sz);
	return vec;
}

void image_to_ascii(const std::span<unsigned char> &data, size_t width, size_t height, size_t channels);

void image_data_to_file(const std::span<unsigned char> &data, size_t width, size_t height, size_t channels, std::filesystem::path outfile);

bool render_diagram(std::string_view outfile = "out.png")
#ifdef MERMAID_NO_RENDERERS
{
	std::cerr << "Renderers are disabled.\n";
	return false;
}
#endif
;

void print_test_summary(std::string_view caption,
		const std::invoke_result_t<decltype(mermaid::syntax::parse_mermaid_md), std::string_view> &res) {
	auto success_parse_status = mermaid::syntax::parse_status::success();
	std::cout << "Test \"" << caption << "\": " << res.error_or(success_parse_status) << std::endl;
}

bool test_app() {
	struct test_case {
		std::string_view caption;
		std::string_view input;
		bool expected_result;
	};


	test_case tests[] {
		{ "Invalid unknown diagram",
		// clang-format off
		R"(```mermaid
vzhuh```)", false
		// clang-format on
		},
		{ "Empty diagram",
		// clang-format off
		R"(```mermaid
	```)", false
		// clang-format on
		},
		{ R"("test" diagram)",
		// clang-format off
		R"(```mermaid
test
	```)", true
		// clang-format on
		},
	};
	for (size_t i = 1; const auto &test : tests) {
		auto res = mermaid::syntax::parse_mermaid_md(test.input);

		print_test_summary(test.caption, res);

		assert(test.expected_result == (bool)res);
		++i;
	}

	render_diagram();
	return true;
}

int main() {
	auto r = test_app();
	if (!r) {
		std::cerr << "test_app() failed\n";
	}
}

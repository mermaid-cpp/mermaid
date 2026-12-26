// SPDX-FileCopyrightText: 2024-2026 mermaid-cpp contributors <https://github.com/mermaid-cpp/mermaid>
//
// SPDX-License-Identifier: MIT

/**
 * @file        : lib.cpp
 * @created     : Thursday Sep 21, 2023 18:25:26 MSK
 */
#include <mermaid/mermaid.hpp>
#include <mermaid/util/scoped_state_restorer.hpp>

#include <algorithm>
#include <concepts>
#include <expected>
#include <functional>
#include <iostream>
#include <iomanip>
#include <memory>
#include <string>
#include <string_view>

#include <assert.h>

#include <fmt/format.h>

#ifdef EMSCRIPTEN
#include <emscripten.h>
#endif

extern "C" int ff() {
#ifdef EMSCRIPTEN
	emscripten_run_script("alert('ff')");
#endif
	return 45;
}

namespace mermaid::syntax {
namespace diagrams = mermaid::diagrams;

class parse_state {
public:
	uint64_t line, column;
	std::string_view input;
	constexpr bool has_tokens() const noexcept {
		return input.size() != 0;
	}

	constexpr std::string_view current() const noexcept {
		std::string_view r = input;
		return r;
	}

	constexpr char cur_char() const noexcept {
		return input.empty() ? '\0' :
			input.front();
	}

	constexpr size_t increment_line() noexcept {
		column = 1;
		return ++line;
	}

	constexpr std::string_view advance_to(size_t n) noexcept {
		std::string_view consumed = input;
		auto total = std::min(n, input.size());
		consumed.remove_suffix(consumed.size() - total);
		auto remaining = total;
		while (remaining > 0) {
			auto newline_pos = input.find('\n');
			// We found newline (possibly), but out of bounds
			if (newline_pos >= remaining) {
				column += remaining;
				input.remove_prefix(remaining);
				break;
			}

			// found newline in bounds (no underflow in -=)
			increment_line();
			newline_pos++;
			remaining -= newline_pos;
			input.remove_prefix(newline_pos);
		}


		return consumed;
	}

	template <typename Fn>
	requires std::predicate<Fn, char>
	constexpr std::string_view take_while(Fn &&fn) noexcept(noexcept(std::invoke(fn, char{}))) {
		std::string_view consumed{input};
		size_t n = 0;
		while (has_tokens() && fn(cur_char())) {
			advance_to(1);
			++n;
		}

		consumed.remove_suffix(consumed.size() - n);
		return consumed;
	}

	/// @brief Advances until check_fn returns true.
	/// @return true if check_fn() returns true.
	///         false if there are no symbols.
	template <typename Fn>
	requires std::predicate<Fn, char>
	constexpr std::string_view take_until(Fn &&check_fn) {
		return take_while(std::not_fn(check_fn));
	}

	/// @brief Helper for creating parse_status from current parse state
	///        line/column.
	constexpr parse_status make_status(std::string_view msg, size_t range = 0, parse_status::type type = parse_status::type::error) const {
		return parse_status(line, column, range, std::string(msg), type);
	}

	constexpr std::unexpected<parse_status> make_unexpected_status(std::string_view msg, size_t range = 0, parse_status::type type = parse_status::type::error) const {
		return std::unexpected(make_status(msg, range, type));
	}
};

constexpr void mermaid_expect(bool cond, const char *msg = "Assertion failed") {
	if (!cond) {
		throw msg;
	}
}

constexpr bool test_new_advance() {
	parse_state state{1,1,"fff\nff\nhueta"};
	auto ret = state.advance_to(1);
	mermaid_expect(ret == "f", "Expected 'f' in consumed token");
	mermaid_expect(state.input == "ff\nff\nhueta", "The remaining string must trim first 'f' and starts with 'ff");
	mermaid_expect(state.line == 1, "The line should not advance");
	mermaid_expect(state.column == 2, "The advance(1) must increment column 1 -> 2");
	ret = state.advance_to(4);
	mermaid_expect(state.input == "f\nhueta");
	mermaid_expect(ret == "ff\nf");
	mermaid_expect(state.column == 2);
	mermaid_expect(state.line == 2);

	return true;
}

static_assert(test_new_advance());

bool some2 = test_new_advance();

constexpr bool starts_with(const parse_state &st, std::string_view substr, bool count_chars = true) {
		return st.input.starts_with(substr);
}

template <typename Container, typename Key>
concept could_find_items_by_key = requires(Container &c, const Key &key) {
	{ c.find(key) };
};

auto is_alpha_num_underscore = [](char c) {
	return c >= 'a' && c <= 'z'
		|| c >= 'A' && c <= 'Z'
		|| c >= '0' && c <= '9'
		|| c == '_';
};

/// Determines the matched token boundaries (from current position
/// in @ref st until @ref token_sentinel_fn returns false) and
/// uses this token to match the matchers in @ref what.
/// @note Depending on @ref what type, the member function find() or
/// generic find() algorithm will be used.
/// @returns Result of find() operation.
template <typename Matchers, typename TokenSentinel, typename Proj = std::identity>
constexpr decltype(auto) match_next_token(std::string_view input, const Matchers &what, TokenSentinel token_sentinel_fn, Proj proj = {}) {

	auto result = std::ranges::find_if_not(input, token_sentinel_fn);
	std::string_view t2{input.begin(), result};
	if constexpr (could_find_items_by_key<Matchers, std::string_view>) {
		return what.find(t2);
	} else {
		return std::ranges::find(what, t2, proj);
	}
}

template <typename Matchers, typename Proj = std::identity>
constexpr decltype(auto) matches_with(std::string_view input, const Matchers &what, Proj proj = {}) {
	return match_next_token(input, what, is_alpha_num_underscore, std::forward<Proj>(proj));
}

static constexpr bool test_matchers() {
	struct test_data {
		std::string_view state;
		bool matched;
	};

	constexpr test_data states[] {
		{"", false},
		{"test", true},
		{"test2", false},
		{"test ", true},
	};
	constexpr std::array<std::string_view, 2> matchers{"test", "sequenceDiagram"};
	using p = std::pair<std::string_view, void(*)()>;
	constexpr std::array matchers2{
		p{"test", []{fmt::print("test");}},
		p{"sequenceDiagram", []{fmt::print("sequenceDiagram");}},

	};

	constexpr auto check_match = [](const test_data &d, const auto &matchers) {
		return (
			(matches_with(d.state, matchers) != matchers.end()) == d.matched
		       );
	};

	constexpr auto check_match2 = [](const test_data &d, const auto &matchers) {
		return (
			(matches_with(d.state, matchers, [](const auto &v) {return v.first; }) != matchers.end()) == d.matched
		       );
	};

	static_assert(check_match(states[0], matchers));
	static_assert(check_match(states[1], matchers));
	static_assert(check_match(states[2], matchers));
	static_assert(check_match(states[3], matchers));

	static_assert(check_match2(states[0], matchers2));
	static_assert(check_match2(states[1], matchers2));
	static_assert(check_match2(states[2], matchers2));
	static_assert(check_match2(states[3], matchers2));

	return true;
}

constexpr bool starts_with_and_advance(parse_state &st, std::string_view substr) {
	size_t size = substr.size();

	if (size > st.input.size()) {
		return false;
	}

	for (auto i = 0; i < size; ++i) {
		if (substr[i] != st.cur_char()) {
			return false;
		} else {
			st.advance_to(1);
		}
	}

	return true;
}

constexpr bool advance_to_next_line(parse_state &st) noexcept {
	st.take_until([](char c){ return c == '\n'; });
	return st.advance_to(1).empty() == false;
}

constexpr bool skip_all_ws(parse_state &st, bool skip_newline = true) {
	auto whitespace = st.take_while([&skip_newline](char c) {
			if (c == ' ' || c == '\t' || c == '\r') {
				return true;
			}
			if (c == '\n' && skip_newline) {
				return true;
			}
			return false;
			});

	return whitespace.empty() == false;
}

std::ostream &explain_parse_error(std::ostream &os, const mermaid::syntax::parse_status &st, std::string_view context) {
	if (st) {
		return os;
	}

	std::string_view line_for_context = context;
	size_t counter = 1;
	while (counter < st.line()) {
		auto res = line_for_context.find_first_of("\n");
		if (res == std::string_view::npos) {
			break;
		}
		line_for_context.remove_prefix(res + 1);
		counter++;
	}
	if (auto res = line_for_context.find_first_of("\n"); res != std::string_view::npos) {
		line_for_context.remove_suffix(line_for_context.size() - res);
	}
	os << line_for_context << "\n";
	std::ios ios(nullptr);
	ios.copyfmt(os);
	os << std::setw(st.column()) << "^";
	if (st.range() != 0) {
		os << std::setfill('~') << std::setw(st.range() - 1) << "^\n";
	}
	os.copyfmt(ios);
	return os;
}

std::ostream & operator <<(std::ostream &os, const parse_status &status) {
	if (status == parse_status::success()) {
		os << "Success";
		return os;
	}

	static const std::string_view statuses[] = {
		"Success",
		"Info",
		"Warning",
		"Error",
	};
	os << statuses[(int)status.type_] << " at line " << status.line_ << ", column "
		<< status.column_;
	if (status.range_ > 1) {
		os << '-' << status.column_ + status.range_;
	}

	if (!status.message_.empty()) {
		os << ": " << status.message_;
	}
	return os;
}

// tests
static constexpr bool test_all() {
	constexpr parse_state state_c(1,1, "test_huest");
	parse_state state(1,1, "test_huest");
	static_assert(starts_with(state_c, "test_"));
	mermaid_expect(starts_with_and_advance(state, "test_") && (state.column == 6));
	parse_state state2(1,1, "\n\n\nhuest");
	mermaid_expect(skip_all_ws(state2) && state2.input == "huest" && state2.line == 4 && state2.column == 1);
	mermaid_expect(!skip_all_ws(state2) && state2.input == "huest" && state2.line == 4 && state2.column == 1);

	parse_state state3(1,1, "test\nhuest\nvzhuh");
	mermaid_expect(advance_to_next_line(state3) && state3.input == "huest\nvzhuh");
	mermaid_expect(advance_to_next_line(state3) && state3.input == "vzhuh");
	mermaid_expect(!advance_to_next_line(state3));
	return true;
}

static_assert(test_all());

template <typename T = parse_state>
constexpr std::expected<std::unique_ptr<core::diagram>, parse_status> parse_test_diagram(T &&state) {
	const auto &in = state.input;
	std::string_view test_label =[&in, &state]() {
		auto np = std::string_view::npos;

		auto end_of_diagram = in.find("```");
		std::string_view new_label = in;
		if (end_of_diagram != np) {
			new_label.remove_suffix(in.length() - end_of_diagram);
		}
		// trim trailing whitespace (until there are
		// non-whitespace characters or newline)
		size_t i = 0;
		bool all_whitespace_on_last_line = false;
		for (const auto c : new_label
				| std::views::reverse) {
			if (c != '\n' &&
				c != ' ' &&
				c != '\t') {
				break;
			} else if (c == '\n') {
				all_whitespace_on_last_line = true;
				break;
			}
			++i;
		}
		if (all_whitespace_on_last_line) {
			new_label.remove_suffix(i + 1);
		}
		state.advance_to(new_label.size());
		return new_label;
	}();
	return std::make_unique<diagrams::test_diagram>(std::string{test_label.data(), test_label.size()});
}

static_assert(parse_test_diagram(parse_state{.input = "\nTest```"}).has_value());

static constexpr void test_parser_test_diagram() {
	struct test_data {
		std::string_view text;
		diagrams::test_diagram expected;
	};

// Workaround for build on non-libcxx:
// as libcxx string could magically
// work w/o allocations on constexpr
// the following tests are fully constexpr
// on libcxx. But another stblibs didn't
// offer such feature, so guard this
// constexpr test on another stdlibs.
// Task #25 tracks status about this issue
// and workaround.
#ifdef _LIBCXX
#define constexpr_on_libcxx constexpr
#define static_assert_if_libcxx static_assert
#else
#define constexpr_on_libcxx const
#define static_assert_if_libcxx assert
#endif

	constexpr_on_libcxx test_data tests[] {
		{"", {""}},
		{"```", {""}},
		{"meow```", {"meow"}},
		{"meow\n```", {"meow"}},
		{"meow\n	```", {"meow"}},
		{"meow\n	", {"meow"}},
		{"meow\n", {"meow"}},
		{"meow\n  purr ", {"meow\n  purr "}},
		{"meow\n  purr ```", {"meow\n  purr "}},
	};
	constexpr auto check_res = [](const test_data &d) {
		return
			*static_cast<diagrams::test_diagram*>(
				parse_test_diagram(
					parse_state{
						.input = d.text})
				.value().get()
			) == d.expected;
	};

	static_assert_if_libcxx(check_res(tests[0]));
	static_assert_if_libcxx(check_res(tests[1]));
	static_assert_if_libcxx(check_res(tests[2]));
	static_assert_if_libcxx(check_res(tests[3]));
	static_assert_if_libcxx(check_res(tests[4]));
	static_assert_if_libcxx(check_res(tests[5]));
	static_assert_if_libcxx(check_res(tests[6]));
	static_assert_if_libcxx(check_res(tests[7]));
	static_assert_if_libcxx(check_res(tests[8]));
}

constexpr std::expected<std::unique_ptr<core::diagram>, parse_status> parse_mermaid(parse_state &state) {
	using namespace std::string_view_literals;

	const auto &in = state.input;


	bool known_diagram = false;
	using factory = decltype(parse_test_diagram<parse_state &>);
	using named_factory = std::pair<std::string_view, factory*>;
	std::array known_diagram_parsers{
		named_factory{"test", parse_test_diagram<parse_state &>}
	};

	auto parser = matches_with(state.input, known_diagram_parsers, [](auto &item) { return item.first; });
	known_diagram = parser != known_diagram_parsers.end();
	if (known_diagram) {
		state.advance_to(parser->first.size());
	}

	if (state.input.empty()) {
		return state.make_unexpected_status("Unexpected EOF while parsing diagram");
	}

	// skip newline after diagram type
	if (in[0] == '\n') {
		state.advance_to(1);
	} else {
		return state.make_unexpected_status(
			known_diagram ? "Expected newline after diagram type" : "Diagram is empty", 1,
			known_diagram ? parse_status::type::error : parse_status::type::info
		);
	}

	if (!known_diagram) {
		return std::make_unique<diagrams::empty_diagram>();
	}
	return parser->second(state);
}

std::expected<std::unique_ptr<core::diagram>, parse_status> parse_mermaid_md(std::string_view in) {
	parse_state state {1, 1, in};
	constexpr std::string_view mermaid_md_block_begin = "```mermaid";
	constexpr std::string_view mermaid_md_block_end = "```";

	if (!starts_with_and_advance(state, mermaid_md_block_begin)) {
		return state.make_unexpected_status("Expected markdown begin block token with mermaid block id(\"```mermaid\")", 3);
	}

	if (!state.has_tokens()) {
		return state.make_unexpected_status("Diagram is empty");
	}

	if (auto cur_chr = state.cur_char(); cur_chr != '\n') {
		return state.make_unexpected_status(
				fmt::format("Expected newline, got unknown token '{}'{}",
						cur_chr, cur_chr == '\0' ? "EOF" : ""), 1
				);
	} else {
		state.advance_to(1);
	}

	auto result = parse_mermaid(state);

	if (!result) {
		return result;
	}

	skip_all_ws(state);

	if (!starts_with(state, mermaid_md_block_end)) {
		return state.make_unexpected_status("Expected markdown end block token (\"```\")",3);
	}
	return result;
}

} // namespace mermaid::syntax

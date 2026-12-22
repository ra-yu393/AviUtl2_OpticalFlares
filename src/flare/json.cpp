#include "json.h"

#include <charconv>
#include <cmath>
#include <cstdio>

namespace flare::json {

const Value* Value::find(std::string_view key) const {
	for (auto it = members_.rbegin(); it != members_.rend(); ++it) {
		if (it->first == key) return &it->second;
	}
	return nullptr;
}

namespace {

void write_string(const std::string& s, std::string& out) {
	out += '"';
	for (const char ch : s) {
		const unsigned char c = static_cast<unsigned char>(ch);
		if (c == '"') out += "\\\"";
		else if (c == '\\') out += "\\\\";
		else if (c == '\n') out += "\\n";
		else if (c == '\r') out += "\\r";
		else if (c == '\t') out += "\\t";
		else if (c < 0x20) {
			char buf[8];
			std::snprintf(buf, sizeof(buf), "\\u%04x", c);
			out += buf;
		} else out += ch;
	}
	out += '"';
}

class Parser {
public:
	Parser(std::string_view text, std::string* error) : s_(text), error_(error) {}

	bool run(Value* out) {
		if (s_.size() >= 3 && s_.substr(0, 3) == "\xEF\xBB\xBF") i_ = 3; // BOM
		if (!value(out, 0)) return false;
		space();
		return i_ == s_.size() || fail("JSON のあとに余分な文字があります");
	}

private:
	static constexpr int kMaxDepth = 32;

	bool fail(const char* what) {
		if (error_ && error_->empty()) *error_ = std::string(what) + "(" + std::to_string(i_) + "バイト目)";
		return false;
	}
	void space() {
		while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n')) i_++;
	}
	bool take(char c) {
		if (i_ < s_.size() && s_[i_] == c) { i_++; return true; }
		return false;
	}
	bool word(std::string_view w) {
		if (s_.substr(i_, w.size()) != w) return fail("値を読めません");
		i_ += w.size();
		return true;
	}

	bool value(Value* out, int depth) {
		if (depth > kMaxDepth) return fail("入れ子が深すぎます");
		space();
		if (i_ >= s_.size()) return fail("途中で終わっています");
		switch (s_[i_]) {
		case '{': return object(out, depth);
		case '[': return array(out, depth);
		case '"': {
			std::string str;
			if (!string(&str)) return false;
			*out = Value(std::move(str));
			return true;
		}
		case 't': *out = Value(true); return word("true");
		case 'f': *out = Value(false); return word("false");
		case 'n': *out = Value(); return word("null");
		default: return number(out);
		}
	}
	bool object(Value* out, int depth) {
		*out = Value::object();
		i_++;
		space();
		if (take('}')) return true;
		for (;;) {
			space();
			std::string key;
			if (i_ >= s_.size() || s_[i_] != '"') return fail("項目名がありません");
			if (!string(&key)) return false;
			space();
			if (!take(':')) return fail("「:」がありません");
			Value v;
			if (!value(&v, depth + 1)) return false;
			out->set(std::move(key), std::move(v));
			space();
			if (take('}')) return true;
			if (!take(',')) return fail("「,」か「}」がありません");
		}
	}
	bool array(Value* out, int depth) {
		*out = Value::array();
		i_++;
		space();
		if (take(']')) return true;
		for (;;) {
			Value v;
			if (!value(&v, depth + 1)) return false;
			out->push(std::move(v));
			space();
			if (take(']')) return true;
			if (!take(',')) return fail("「,」か「]」がありません");
		}
	}
	bool number(Value* out) {
		double d = 0;
		const char* begin = s_.data() + i_;
		const char* end = s_.data() + s_.size();
		if (*begin != '-' && (*begin < '0' || *begin > '9')) return fail("値を読めません");
		const auto r = std::from_chars(begin, end, d);
		if (r.ec != std::errc() || !std::isfinite(d)) return fail("数値を読めません");
		i_ += static_cast<size_t>(r.ptr - begin);
		*out = Value(d);
		return true;
	}
	bool hex4(unsigned* out) {
		if (i_ + 4 > s_.size()) return fail("\\u の後ろが足りません");
		const auto r = std::from_chars(s_.data() + i_, s_.data() + i_ + 4, *out, 16);
		if (r.ec != std::errc() || r.ptr != s_.data() + i_ + 4) return fail("\\u の値を読めません");
		i_ += 4;
		return true;
	}
	static void utf8(unsigned c, std::string* out) {
		auto put = [&](unsigned b) { out->push_back(static_cast<char>(b)); };
		if (c < 0x80) put(c);
		else if (c < 0x800) { put(0xC0 | (c >> 6)); put(0x80 | (c & 63)); }
		else if (c < 0x10000) { put(0xE0 | (c >> 12)); put(0x80 | ((c >> 6) & 63)); put(0x80 | (c & 63)); }
		else { put(0xF0 | (c >> 18)); put(0x80 | ((c >> 12) & 63)); put(0x80 | ((c >> 6) & 63)); put(0x80 | (c & 63)); }
	}
	bool string(std::string* out) {
		i_++;
		while (i_ < s_.size()) {
			const char c = s_[i_++];
			if (c == '"') return true;
			if (c != '\\') { out->push_back(c); continue; }
			if (i_ >= s_.size()) break;
			const char e = s_[i_++];
			switch (e) {
			case '"': case '\\': case '/': out->push_back(e); break;
			case 'b': out->push_back('\b'); break;
			case 'f': out->push_back('\f'); break;
			case 'n': out->push_back('\n'); break;
			case 'r': out->push_back('\r'); break;
			case 't': out->push_back('\t'); break;
			case 'u': {
				unsigned u = 0;
				if (!hex4(&u)) return false;
				if (u >= 0xD800 && u < 0xDC00) { // サロゲートの組
					unsigned lo = 0;
					if (s_.substr(i_, 2) != "\\u") return fail("サロゲートの組が欠けています");
					i_ += 2;
					if (!hex4(&lo)) return false;
					if (lo < 0xDC00 || lo > 0xDFFF) return fail("サロゲートの組が不正です");
					u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
				} else if (u >= 0xDC00 && u <= 0xDFFF) {
					return fail("サロゲートの組が不正です");
				}
				utf8(u, out);
				break;
			}
			default: return fail("不明なエスケープです");
			}
		}
		return fail("文字列が閉じていません");
	}

	std::string_view s_;
	size_t i_ = 0;
	std::string* error_;
};

} // namespace

void Value::write(std::string& out) const {
	switch (type_) {
	case Type::Null: out += "null"; break;
	case Type::Bool: out += bool_ ? "true" : "false"; break;
	case Type::Number: {
		char buf[40];
		// 項目は float で持つので、float に戻して同じになる一番短い形で書く
		const auto r = std::to_chars(buf, buf + sizeof(buf), static_cast<float>(std::isfinite(number_) ? number_ : 0.0));
		out.append(buf, r.ptr);
		break;
	}
	case Type::String: write_string(string_, out); break;
	case Type::Array: {
		out += '[';
		bool first = true;
		for (const auto& v : items_) {
			if (!first) out += ',';
			first = false;
			v.write(out);
		}
		out += ']';
		break;
	}
	case Type::Object: {
		out += '{';
		bool first = true;
		for (const auto& m : members_) {
			if (!first) out += ',';
			first = false;
			write_string(m.first, out);
			out += ':';
			m.second.write(out);
		}
		out += '}';
		break;
	}
	}
}

std::string Value::dump() const {
	std::string out;
	write(out);
	return out;
}

bool parse(std::string_view text, Value* out, std::string* error) {
	if (error) error->clear();
	Value v;
	if (!Parser(text, error).run(&v)) return false;
	*out = std::move(v);
	return true;
}

} // namespace flare::json

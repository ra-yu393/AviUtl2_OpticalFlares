#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 小さな JSON の読み書き(UTF-8)。例外は使わず、壊れた入力でも落ちない。
namespace flare::json {

class Value {
public:
	enum class Type { Null, Bool, Number, String, Array, Object };
	using Member = std::pair<std::string, Value>;

	Value() = default;
	Value(bool b) : type_(Type::Bool), bool_(b) {}
	Value(double n) : type_(Type::Number), number_(n) {}
	Value(int n) : type_(Type::Number), number_(n) {}
	Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
	Value(const char* s) : type_(Type::String), string_(s) {}
	static Value array() { Value v; v.type_ = Type::Array; return v; }
	static Value object() { Value v; v.type_ = Type::Object; return v; }

	Type type() const { return type_; }
	bool is_number() const { return type_ == Type::Number; }
	bool is_string() const { return type_ == Type::String; }
	bool is_bool() const { return type_ == Type::Bool; }
	bool is_array() const { return type_ == Type::Array; }
	bool is_object() const { return type_ == Type::Object; }

	bool boolean() const { return bool_; }
	double number() const { return number_; }
	const std::string& string() const { return string_; }
	const std::vector<Value>& items() const { return items_; }
	const std::vector<Member>& members() const { return members_; }

	void push(Value v) { items_.push_back(std::move(v)); }
	void set(std::string key, Value v) { members_.emplace_back(std::move(key), std::move(v)); }
	// 無ければ nullptr。同じ名前が複数あるときは後ろを使う
	const Value* find(std::string_view key) const;

	// 改行なしの1行で書き出す(オブジェクトの文字列項目に入れるため)
	std::string dump() const;

private:
	void write(std::string& out) const;
	Type type_ = Type::Null;
	bool bool_ = false;
	double number_ = 0;
	std::string string_;
	std::vector<Value> items_;
	std::vector<Member> members_;
};

// 失敗したら false。error に理由(日本語)が入る
bool parse(std::string_view text, Value* out, std::string* error);

} // namespace flare::json

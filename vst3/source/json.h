// Just enough JSON to read a bank.json.
#pragma once
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace json {

struct Value {
	enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
	double num = 0;
	std::string str;
	std::vector<Value> arr;
	std::vector<std::pair<std::string, Value>> obj;

	const Value& operator[] (const char* key) const
	{
		static const Value none;
		for (const auto& kv : obj) if (kv.first == key) return kv.second;
		return none;
	}
	const Value& operator[] (size_t i) const { static const Value none; return i < arr.size () ? arr[i] : none; }
	bool has (const char* key) const { return (*this)[key].type != Null; }
	double number (double fallback = 0) const { return type == Num ? num : type == Bool ? num : fallback; }
	size_t size () const { return arr.size (); }
};

class Parser {
public:
	explicit Parser (const std::string& text) : s (text) {}
	bool parse (Value& out) { ws (); return value (out, 0); }

private:
	const std::string& s;
	size_t i = 0;
	void ws () { while (i < s.size () && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }
	bool lit (const char* w) { size_t n = 0; while (w[n]) n++; if (s.compare (i, n, w) != 0) return false; i += n; return true; }
	bool string (std::string& out)
	{
		if (i >= s.size () || s[i] != '"') return false;
		for (i++; i < s.size () && s[i] != '"'; i++) {
			if (s[i] != '\\') { out += s[i]; continue; }
			if (++i >= s.size ()) return false;
			switch (s[i]) {
				case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
				case 'b': out += '\b'; break; case 'f': out += '\f'; break;
				case 'u': { // the text is only shown, never played: keep the BMP character as UTF-8
					if (i + 4 >= s.size ()) return false;
					const unsigned c = (unsigned)std::strtoul (s.substr (i + 1, 4).c_str (), nullptr, 16);
					i += 4;
					if (c < 0x80) out += (char)c;
					else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
					else { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
					break;
				}
				default: out += s[i];
			}
		}
		if (i >= s.size ()) return false;
		i++;
		return true;
	}
	bool value (Value& v, int depth)
	{
		if (depth > 32 || i >= s.size ()) return false;
		const char c = s[i];
		if (c == '{') {
			v.type = Value::Obj; i++; ws ();
			if (i < s.size () && s[i] == '}') { i++; return true; }
			for (;;) {
				std::string key; ws ();
				if (!string (key)) return false;
				ws (); if (i >= s.size () || s[i++] != ':') return false; ws ();
				v.obj.emplace_back (key, Value ());
				if (!value (v.obj.back ().second, depth + 1)) return false;
				ws (); if (i >= s.size ()) return false;
				if (s[i] == ',') { i++; continue; }
				if (s[i] == '}') { i++; return true; }
				return false;
			}
		}
		if (c == '[') {
			v.type = Value::Arr; i++; ws ();
			if (i < s.size () && s[i] == ']') { i++; return true; }
			for (;;) {
				ws ();
				v.arr.emplace_back ();
				if (!value (v.arr.back (), depth + 1)) return false;
				ws (); if (i >= s.size ()) return false;
				if (s[i] == ',') { i++; continue; }
				if (s[i] == ']') { i++; return true; }
				return false;
			}
		}
		if (c == '"') { v.type = Value::Str; return string (v.str); }
		if (lit ("true")) { v.type = Value::Bool; v.num = 1; return true; }
		if (lit ("false")) { v.type = Value::Bool; v.num = 0; return true; }
		if (lit ("null")) { v.type = Value::Null; return true; }
		char* end = nullptr;
		v.num = std::strtod (s.c_str () + i, &end);
		if (end == s.c_str () + i) return false;
		i = (size_t)(end - s.c_str ());
		v.type = Value::Num;
		return true;
	}
};

} // namespace json

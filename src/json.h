#pragma once
// 极小 JSON 解析/构建工具（仅覆盖本项目所需）
#include <string>
#include <vector>
#include <utility>
#include <cstdlib>

namespace js {

struct Value {
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    const Value* Find(const char* key) const {
        if (t != OBJ) return nullptr;
        for (auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    std::string Str(const char* key, const std::string& def = std::string()) const {
        const Value* v = Find(key);
        return (v && v->t == STR) ? v->s : def;
    }
    bool Bool(const char* key, bool def = false) const {
        const Value* v = Find(key);
        if (!v) return def;
        if (v->t == BOOL) return v->b;
        if (v->t == NUM) return v->n != 0;
        return def;
    }
};

class Parser {
public:
    explicit Parser(const std::string& t) : s_(t) {}
    bool Parse(Value& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return true;
    }
private:
    const std::string& s_;
    size_t i_ = 0;

    void SkipWs() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { i_++; continue; }
            break;
        }
    }
    bool Literal(const char* lit) {
        size_t n = strlen(lit);
        if (s_.compare(i_, n, lit) != 0) return false;
        i_ += n;
        return true;
    }
    bool ParseValue(Value& v) {
        SkipWs();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '{') return ParseObj(v);
        if (c == '[') return ParseArr(v);
        if (c == '"') { v.t = Value::STR; return ParseStr(v.s); }
        if (c == 't') { if (!Literal("true")) return false; v.t = Value::BOOL; v.b = true; return true; }
        if (c == 'f') { if (!Literal("false")) return false; v.t = Value::BOOL; v.b = false; return true; }
        if (c == 'n') { if (!Literal("null")) return false; v.t = Value::NUL; return true; }
        return ParseNum(v);
    }
    bool ParseNum(Value& v) {
        size_t start = i_;
        while (i_ < s_.size()) {
            char c = s_[i_];
            if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') i_++;
            else break;
        }
        if (i_ == start) return false;
        v.t = Value::NUM;
        v.n = atof(s_.substr(start, i_ - start).c_str());
        return true;
    }
    bool ParseStr(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        i_++;
        out.clear();
        while (i_ < s_.size()) {
            unsigned char c = (unsigned char)s_[i_++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back((char)c); continue; }
            if (i_ >= s_.size()) return false;
            char e = s_[i_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i_ + 4 > s_.size()) return false;
                    unsigned cp = (unsigned)strtoul(s_.substr(i_, 4).c_str(), nullptr, 16);
                    i_ += 4;
                    if (cp < 0x80) out.push_back((char)cp);
                    else if (cp < 0x800) {
                        out.push_back((char)(0xC0 | (cp >> 6)));
                        out.push_back((char)(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back((char)(0xE0 | (cp >> 12)));
                        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back((char)(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: out.push_back(e); break;
            }
        }
        return false;
    }
    bool ParseArr(Value& v) {
        v.t = Value::ARR;
        i_++;  // [
        SkipWs();
        if (i_ < s_.size() && s_[i_] == ']') { i_++; return true; }
        while (i_ < s_.size()) {
            Value e;
            if (!ParseValue(e)) return false;
            v.arr.push_back(std::move(e));
            SkipWs();
            if (i_ < s_.size() && s_[i_] == ',') { i_++; continue; }
            if (i_ < s_.size() && s_[i_] == ']') { i_++; return true; }
            return false;
        }
        return false;
    }
    bool ParseObj(Value& v) {
        v.t = Value::OBJ;
        i_++;  // {
        SkipWs();
        if (i_ < s_.size() && s_[i_] == '}') { i_++; return true; }
        while (i_ < s_.size()) {
            SkipWs();
            std::string key;
            if (!ParseStr(key)) return false;
            SkipWs();
            if (i_ >= s_.size() || s_[i_] != ':') return false;
            i_++;
            Value val;
            if (!ParseValue(val)) return false;
            v.obj.emplace_back(std::move(key), std::move(val));
            SkipWs();
            if (i_ < s_.size() && s_[i_] == ',') { i_++; continue; }
            if (i_ < s_.size() && s_[i_] == '}') { i_++; return true; }
            return false;
        }
        return false;
    }
};

inline bool Parse(const std::string& text, Value& out) {
    Parser p(text);
    return p.Parse(out);
}

}  // namespace js

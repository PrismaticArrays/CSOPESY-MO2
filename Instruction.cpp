#include "Instruction.h"
#include <cctype>
#include <cstdlib>
#include <algorithm>

namespace {

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace((unsigned char)s[b])) ++b;
    while (e > b && std::isspace((unsigned char)s[e - 1])) --e;
    return s.substr(b, e - b);
}

// Split on 'sep' while ignoring separators inside "double quotes".
std::vector<std::string> splitOutsideQuotes(const std::string& s, char sep) {
    std::vector<std::string> parts;
    std::string cur;
    bool inQ = false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size() && s[i + 1] == '"') { cur += '"'; ++i; continue; } // \" -> "
        if (c == '"') inQ = !inQ;
        if (c == sep && !inQ) { parts.push_back(cur); cur.clear(); }
        else cur += c;
    }
    parts.push_back(cur);
    return parts;
}

bool isIdent(const std::string& t) {
    if (t.empty() || !(std::isalpha((unsigned char)t[0]) || t[0] == '_')) return false;
    for (char c : t) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}

bool intern(const std::string& name, std::vector<std::string>& names, uint8_t& id) {
    for (size_t i = 0; i < names.size(); ++i) if (names[i] == name) { id = (uint8_t)i; return true; }
    if (names.size() >= 255) return false;
    names.push_back(name);
    id = (uint8_t)(names.size() - 1);
    return true;
}

bool parseNumber(const std::string& t, unsigned long long& v) {
    if (t.empty()) return false;
    int base = 10; size_t i = 0;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) { base = 16; i = 2; }
    if (i >= t.size()) return false;
    for (size_t k = i; k < t.size(); ++k) {
        unsigned char c = (unsigned char)t[k];
        if (base == 10 ? !std::isdigit(c) : !std::isxdigit(c)) return false;
    }
    if (t.size() - i > 15) { v = ~0ULL; return true; }          // absurdly large -> clamp
    v = std::strtoull(t.c_str() + i, nullptr, base);
    return true;
}

bool parseOperand(const std::string& t, std::vector<std::string>& names, Operand& o) {
    if (t.empty()) return false;
    if (std::isdigit((unsigned char)t[0])) {
        unsigned long long v;
        if (!parseNumber(t, v)) return false;
        o.isVar = false; o.value = (uint16_t)std::min<unsigned long long>(v, 65535ULL);   // clamp to uint16
        return true;
    }
    if (!isIdent(t)) return false;
    o.isVar = true;
    return intern(t, names, o.var);
}

bool parseHexAddr(const std::string& t, uint32_t& a) {
    if (t.size() < 3 || t[0] != '0' || (t[1] != 'x' && t[1] != 'X')) return false;
    unsigned long long v;
    if (!parseNumber(t, v)) return false;
    a = (uint32_t)std::min<unsigned long long>(v, 0xFFFFFFFFULL);
    return true;
}

bool parseOne(const std::string& stmt, Instruction& in, std::vector<std::string>& names) {
    std::string s = trim(stmt);
    size_t p = 0;
    while (p < s.size() && (std::isalpha((unsigned char)s[p]))) ++p;
    std::string opc = s.substr(0, p);
    std::transform(opc.begin(), opc.end(), opc.begin(), [](unsigned char c) { return (char)std::toupper(c); });
    std::string rest = trim(s.substr(p));

    if (opc == "PRINT") {
        if (rest.size() < 2 || rest.front() != '(' || rest.back() != ')') return false;
        std::string inner = trim(rest.substr(1, rest.size() - 2));
        if (inner.empty()) return false;
        in.op = Op::PRINT;
        for (auto& raw : splitOutsideQuotes(inner, '+')) {
            std::string t = trim(raw);
            PrintTerm term;
            if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
                term.lit = t.substr(1, t.size() - 2);
            } else if (isIdent(t)) {
                term.isVar = true;
                if (!intern(t, names, term.var)) return false;
            } else return false;
            in.terms.push_back(term);
        }
        return true;
    }

    for (char& c : rest) if (c == '(' || c == ')' || c == ',') c = ' ';
    std::vector<std::string> tok;
    { std::string cur; for (char c : rest) { if (std::isspace((unsigned char)c)) { if (!cur.empty()) tok.push_back(cur), cur.clear(); } else cur += c; } if (!cur.empty()) tok.push_back(cur); }

    if (opc == "DECLARE") {
        if (tok.size() != 2 || !isIdent(tok[0])) return false;
        in.op = Op::DECLARE; in.a.isVar = true;
        return intern(tok[0], names, in.a.var) && parseOperand(tok[1], names, in.b);
    }
    if (opc == "ADD" || opc == "SUBTRACT") {
        if (tok.size() != 3 || !isIdent(tok[0])) return false;
        in.op = (opc == "ADD") ? Op::ADD : Op::SUBTRACT; in.a.isVar = true;
        return intern(tok[0], names, in.a.var) && parseOperand(tok[1], names, in.b) && parseOperand(tok[2], names, in.c);
    }
    if (opc == "SLEEP") {
        if (tok.size() != 1) return false;
        in.op = Op::SLEEP;
        return parseOperand(tok[0], names, in.b) && !in.b.isVar;
    }
    if (opc == "READ") {
        if (tok.size() != 2 || !isIdent(tok[0])) return false;
        in.op = Op::READ; in.a.isVar = true;
        return intern(tok[0], names, in.a.var) && parseHexAddr(tok[1], in.addr);
    }
    if (opc == "WRITE") {
        if (tok.size() != 2) return false;
        in.op = Op::WRITE;
        return parseHexAddr(tok[0], in.addr) && parseOperand(tok[1], names, in.b);
    }
    return false;
}

uint64_t splitmix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

} // namespace

bool parseUserProgram(const std::string& src, std::vector<Instruction>& out,
                      std::vector<std::string>& varNames) {
    out.clear();
    for (auto& stmt : splitOutsideQuotes(src, ';')) {
        if (trim(stmt).empty()) continue;
        Instruction in;
        if (!parseOne(stmt, in, varNames)) return false;
        out.push_back(in);
        if (out.size() > 50) return false;
    }
    return !out.empty();
}

Instruction generateInstruction(uint64_t seed, uint64_t index, uint32_t memSize, const std::string& procName) {
    uint64_t r = splitmix(seed ^ splitmix(index));
    auto next = [&r]() { r = splitmix(r); return r; };
    auto var = [&]() { return (uint8_t)(next() % kGeneratedVarCount); };

    Instruction in;
    int roll = (int)(r % 100);
    bool haveData = memSize >= 66;                       // a data area exists beyond the 64-byte symbol table
    uint32_t dataSpan = haveData ? (memSize - 2 - 64) / 2 + 1 : 0;   // number of even slots in [64, memSize-2]

    if (roll < 20) {                                      // PRINT
        in.op = Op::PRINT;
        if (next() % 2) { PrintTerm t; t.lit = "Hello world from " + procName + "!"; in.terms.push_back(t); }
        else { PrintTerm t; t.lit = "Value from: "; in.terms.push_back(t); PrintTerm v; v.isVar = true; v.var = var(); in.terms.push_back(v); }
    } else if (roll < 35) {                               // DECLARE
        in.op = Op::DECLARE; in.a.isVar = true; in.a.var = var(); in.b.value = (uint16_t)(next() % 1000);
    } else if (roll < 70) {                  // ADD / SUBTRACT
        in.op = (roll < 55) ? Op::ADD : Op::SUBTRACT;
        in.a.isVar = true; in.a.var = var();
        in.b.isVar = true; in.b.var = var();
        if (next() % 2) { in.c.isVar = true; in.c.var = var(); } else in.c.value = (uint16_t)(next() % 10 + 1);
    } else if (roll < 73) {                               // SLEEP
        in.op = Op::SLEEP; in.b.value = (uint16_t)(next() % 5 + 1);
    } else if (roll < 87 && haveData) {                   // READ
        in.op = Op::READ; in.a.isVar = true; in.a.var = var();
        in.addr = 64 + (uint32_t)(next() % dataSpan) * 2;
    } else if (haveData) {                                // WRITE
        in.op = Op::WRITE; in.addr = 64 + (uint32_t)(next() % dataSpan) * 2;
        if (next() % 2) { in.b.isVar = true; in.b.var = var(); } else in.b.value = (uint16_t)(next() % 65536);
    } else {                                              // 64-byte process: no data area -> DECLARE
        in.op = Op::DECLARE; in.a.isVar = true; in.a.var = var(); in.b.value = (uint16_t)(next() % 1000);
    }
    return in;
}

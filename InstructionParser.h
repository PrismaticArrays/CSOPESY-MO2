#ifndef INSTRUCTIONPARSER_H
#define INSTRUCTIONPARSER_H

#include <string>
#include <vector>
#include <sstream>
#include <cctype>
#include "instruction.h"

namespace parser {

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// The shell hands us:  DECLARE x 1; PRINT(\"Result: \" + x)   ->  turn \" into "
inline std::string unescapeQuotes(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '"') { out += '"'; ++i; }
        else out += s[i];
    }
    return out;
}

// Split on ';' but not inside "quotes".
inline std::vector<std::string> splitStatements(const std::string& s) {
    std::vector<std::string> parts;
    std::string cur;
    bool inQuote = false;
    for (char c : s) {
        if (c == '"') inQuote = !inQuote;
        if (c == ';' && !inQuote) { parts.push_back(cur); cur.clear(); }
        else cur += c;
    }
    parts.push_back(cur);
    return parts;
}

inline bool parseOperand(const std::string& t, Operand& o) {
    if (t.empty()) return false;
    if (std::isdigit(static_cast<unsigned char>(t[0]))) {
        for (char c : t) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        unsigned long v = std::stoul(t);
        o = makeLiteral(static_cast<uint16_t>(v > 65535 ? 65535 : v));   // clamp to uint16
    } else {
        o = makeVar(t);
    }
    return true;
}

inline bool parseAddress(const std::string& t, uint32_t& addr) {
    if (t.size() < 3 || t[0] != '0' || (t[1] != 'x' && t[1] != 'X')) return false;
    for (size_t i = 2; i < t.size(); ++i) if (!std::isxdigit(static_cast<unsigned char>(t[i]))) return false;
    if (t.size() > 10) return false;                       // > 8 hex digits
    addr = static_cast<uint32_t>(std::stoul(t, nullptr, 16));
    return true;
}

inline bool parseOne(const std::string& stmt, Instruction& out) {
    std::stringstream ss(stmt);
    std::string op;
    ss >> op;

    if (op.compare(0, 5, "PRINT") == 0) {                 // PRINT("text" + var)
        size_t l = stmt.find('('), r = stmt.rfind(')');
        if (l == std::string::npos || r == std::string::npos || r < l) return false;
        std::string inner = trim(stmt.substr(l + 1, r - l - 1));
        size_t q1 = inner.find('"'), q2 = inner.rfind('"');
        if (q1 == std::string::npos || q2 == q1) return false;
        out.type = InstructionType::PRINT;
        out.text = inner.substr(q1 + 1, q2 - q1 - 1);
        size_t plus = inner.find('+', q2);
        if (plus != std::string::npos) {
            std::stringstream vs(inner.substr(plus + 1));
            vs >> out.printVar;
            if (out.printVar.empty()) return false;
        }
        return true;
    }

    std::string t1, t2, t3, extra;
    if (op == "DECLARE") {                                  // DECLARE var value
        if (!(ss >> t1 >> t2) || (ss >> extra)) return false;
        out.type = InstructionType::DECLARE;
        out.var1 = t1;
        return parseOperand(t2, out.a);
    }
    if (op == "ADD" || op == "SUBTRACT") {                  // ADD dest a b
        if (!(ss >> t1 >> t2 >> t3) || (ss >> extra)) return false;
        out.type = (op == "ADD") ? InstructionType::ADD : InstructionType::SUBTRACT;
        out.var1 = t1;
        return parseOperand(t2, out.a) && parseOperand(t3, out.b);
    }
    if (op == "WRITE") {                                    // WRITE 0xADDR value|var
        if (!(ss >> t1 >> t2) || (ss >> extra)) return false;
        out.type = InstructionType::WRITE;
        return parseAddress(t1, out.address) && parseOperand(t2, out.a);
    }
    if (op == "READ") {                                     // READ var 0xADDR
        if (!(ss >> t1 >> t2) || (ss >> extra)) return false;
        out.type = InstructionType::READ;
        out.var1 = t1;
        return parseAddress(t2, out.address);
    }
    if (op == "SLEEP") {
        int n;
        if (!(ss >> n) || n < 0 || n > 255 || (ss >> extra)) return false;
        out.type = InstructionType::SLEEP;
        out.sleepTicks = static_cast<uint8_t>(n);
        return true;
    }
    return false;
}

// Returns false on any malformed statement. Caller checks 1..50 count.
inline bool parseInstructions(const std::string& raw, std::vector<Instruction>& out) {
    out.clear();
    for (const std::string& piece : splitStatements(raw)) {
        std::string stmt = trim(piece);
        if (stmt.empty()) continue;                         // tolerate trailing ';'
        Instruction inst;
        if (!parseOne(stmt, inst)) return false;
        out.push_back(inst);
    }
    return !out.empty();
}

} // namespace parser

#endif // INSTRUCTIONPARSER_H

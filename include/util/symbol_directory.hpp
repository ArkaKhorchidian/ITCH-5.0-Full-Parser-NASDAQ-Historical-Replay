// include/util/symbol_directory.hpp
// Maps ITCH stock locate codes to symbol strings and vice versa.
//
// The ITCH 5.0 spec uses a "stock locate" code (uint16) as a compact
// per-message identifier for each symbol. The mapping is established by
// StockDirectory messages ('R') at the start of each trading day file.
// All subsequent messages reference the symbol by locate code, not by
// the 8-char ASCII name.
//
// Reference: NASDAQ TotalView-ITCH 5.0 Specification, Section 4.2

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <optional>
#include <algorithm>
#include <cctype>

namespace itch {

// ---------------------------------------------------------------------------
// Per-symbol metadata populated from StockDirectory messages
// ---------------------------------------------------------------------------
struct SymbolInfo {
    uint16_t    stock_locate;
    std::string symbol;         // Trimmed ASCII symbol (e.g. "AAPL")
    char        market_category;
    char        financial_status;
    uint32_t    round_lot_size;
    char        issue_classification;
    char        authenticity;
};

// ---------------------------------------------------------------------------
// SymbolDirectory: bidirectional lookup between locate code and symbol string.
//
// Thread-safety: single-threaded. Callers must synchronize if needed.
// ---------------------------------------------------------------------------
class SymbolDirectory {
public:
    // Register a symbol from a parsed StockDirectory message.
    // If the locate code already exists, the entry is updated (overwrites).
    void add(const SymbolInfo& info);

    // Convenience overload — constructs a SymbolInfo from raw fields.
    void add(uint16_t locate, std::string_view raw_symbol_8chars,
             char market_cat = ' ', char fin_status = ' ',
             uint32_t round_lot = 100, char issue_class = ' ', char auth = 'P');

    // Look up symbol string from locate code.
    // Returns empty string if locate not registered.
    std::string_view symbol(uint16_t locate) const noexcept;

    // Look up locate code from symbol string (e.g. "AAPL").
    // Returns 0 if not found (0 is never a valid locate code).
    uint16_t locate(std::string_view symbol) const noexcept;

    // Look up full SymbolInfo from locate code.
    const SymbolInfo* info(uint16_t locate) const noexcept;

    // Check if a locate code is registered.
    bool has(uint16_t locate) const noexcept;

    // Number of registered symbols
    size_t size() const noexcept { return by_locate_.size(); }

    // Iterate all symbols (e.g. for multi-book construction)
    const std::unordered_map<uint16_t, SymbolInfo>& all() const noexcept {
        return by_locate_;
    }

    // Clear all entries
    void clear() noexcept {
        by_locate_.clear();
        by_symbol_.clear();
    }

    // Return sorted list of all symbols (for display)
    std::vector<std::string> sorted_symbols() const;

private:
    // Primary: locate code → SymbolInfo
    std::unordered_map<uint16_t, SymbolInfo> by_locate_;
    // Secondary: symbol string → locate code
    std::unordered_map<std::string, uint16_t> by_symbol_;

    // Trim trailing spaces from an 8-char padded symbol field
    static std::string trim_symbol(std::string_view raw, size_t n = 8);
};

// ---------------------------------------------------------------------------
// Inline implementations
// ---------------------------------------------------------------------------

inline std::string SymbolDirectory::trim_symbol(std::string_view raw, size_t n) {
    size_t len = std::min(raw.size(), n);
    while (len > 0 && raw[len-1] == ' ') --len;
    return std::string(raw.substr(0, len));
}

inline void SymbolDirectory::add(const SymbolInfo& info) {
    by_locate_[info.stock_locate] = info;
    by_symbol_[info.symbol]       = info.stock_locate;
}

inline void SymbolDirectory::add(uint16_t locate, std::string_view raw_symbol_8chars,
                                  char market_cat, char fin_status,
                                  uint32_t round_lot, char issue_class, char auth) {
    SymbolInfo info;
    info.stock_locate         = locate;
    info.symbol               = trim_symbol(raw_symbol_8chars);
    info.market_category      = market_cat;
    info.financial_status     = fin_status;
    info.round_lot_size       = round_lot;
    info.issue_classification = issue_class;
    info.authenticity         = auth;
    add(info);
}

inline std::string_view SymbolDirectory::symbol(uint16_t locate) const noexcept {
    auto it = by_locate_.find(locate);
    if (it == by_locate_.end()) return {};
    return it->second.symbol;
}

inline uint16_t SymbolDirectory::locate(std::string_view sym) const noexcept {
    std::string key(sym);
    auto it = by_symbol_.find(key);
    if (it == by_symbol_.end()) return 0;
    return it->second;
}

inline const SymbolInfo* SymbolDirectory::info(uint16_t locate) const noexcept {
    auto it = by_locate_.find(locate);
    if (it == by_locate_.end()) return nullptr;
    return &it->second;
}

inline bool SymbolDirectory::has(uint16_t locate) const noexcept {
    return by_locate_.count(locate) > 0;
}

inline std::vector<std::string> SymbolDirectory::sorted_symbols() const {
    std::vector<std::string> result;
    result.reserve(by_locate_.size());
    for (const auto& [loc, info] : by_locate_) {
        result.push_back(info.symbol);
    }
    std::sort(result.begin(), result.end());
    return result;
}

} // namespace itch

// include/book/multi_book.hpp
// Symbol → BookBuilder map for the full NASDAQ universe.
//
// MultiBook maintains one BookBuilder per symbol and routes incoming ITCH
// messages to the correct book based on stock_locate code. This enables
// full-universe order book reconstruction in a single pass through the file.
//
// For single-symbol analysis, use BookBuilder directly.
// For cross-symbol microstructure research (e.g. pairs trading, sector
// depth analysis), MultiBook gives you the complete picture.

#pragma once

#include "book_builder.hpp"
#include "util/symbol_directory.hpp"

#include <unordered_map>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <functional>

namespace itch {
namespace book {

// ---------------------------------------------------------------------------
// MultiBook: manages the full universe of per-symbol order books.
// ---------------------------------------------------------------------------
class MultiBook {
public:
    MultiBook() = default;

    // Initialize from a SymbolDirectory (call after replaying StockDirectory
    // messages, or after loading the symbol directory from a prior run).
    void init(const SymbolDirectory& dir);

    // -----------------------------------------------------------------------
    // Message routing: route incoming parsed messages to the correct book.
    // If no book exists for stock_locate, the message is silently ignored.
    // -----------------------------------------------------------------------
    void on_add_order(const ParsedAddOrder& msg);
    void on_add_order_mpid(const ParsedAddOrderMPID& msg);
    void on_order_executed(const ParsedOrderExecuted& msg);
    void on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg);
    void on_order_cancel(const ParsedOrderCancel& msg);
    void on_order_delete(const ParsedOrderDelete& msg);
    void on_order_replace(const ParsedOrderReplace& msg);

    // -----------------------------------------------------------------------
    // Access a specific book by symbol name or locate code.
    // Returns nullptr if not found.
    // -----------------------------------------------------------------------
    BookBuilder*       get(uint16_t locate) noexcept;
    const BookBuilder* get(uint16_t locate) const noexcept;
    BookBuilder*       get(const std::string& symbol) noexcept;
    const BookBuilder* get(const std::string& symbol) const noexcept;

    // -----------------------------------------------------------------------
    // Snapshot queries
    // -----------------------------------------------------------------------

    // Get best bid/ask for a symbol (returns nullopt if not found or empty)
    std::optional<std::pair<int64_t,int64_t>> best_quote(const std::string& symbol) const noexcept;
    std::optional<std::pair<int64_t,int64_t>> best_quote(uint16_t locate) const noexcept;

    // -----------------------------------------------------------------------
    // Iteration and bulk operations
    // -----------------------------------------------------------------------

    // Iterate all books
    void for_each(std::function<void(uint16_t, BookBuilder&)> fn);
    void for_each(std::function<void(uint16_t, const BookBuilder&)> fn) const;

    // Number of registered symbols
    size_t symbol_count() const noexcept { return books_.size(); }

    // List all symbols with active books
    std::vector<std::string> symbols() const;

    // Reset all books to empty state
    void reset_all();

    // Remove symbols with zero orders (free memory after a day's replay)
    void prune_empty();

    // -----------------------------------------------------------------------
    // Aggregate statistics across all books
    // -----------------------------------------------------------------------
    struct AggregateStats {
        size_t   total_symbols;
        uint64_t total_add_orders;
        uint64_t total_executions;
        uint64_t total_cancels;
        uint64_t total_deletes;
        uint64_t total_replaces;
        uint64_t total_errors;
        uint64_t total_order_volume;
        uint64_t total_executed_volume;
    };

    AggregateStats aggregate_stats() const;

private:
    // Primary map: locate code → BookBuilder
    std::unordered_map<uint16_t, BookBuilder> books_;
    // Secondary map: symbol → locate code (for name-based lookup)
    std::unordered_map<std::string, uint16_t> by_name_;
};

// ---------------------------------------------------------------------------
// Inline implementations
// ---------------------------------------------------------------------------

inline void MultiBook::init(const SymbolDirectory& dir) {
    books_.clear();
    by_name_.clear();
    books_.reserve(dir.size());
    by_name_.reserve(dir.size());
    for (const auto& [locate, info] : dir.all()) {
        books_.emplace(locate, BookBuilder(info.symbol));
        by_name_[info.symbol] = locate;
    }
}

inline BookBuilder* MultiBook::get(uint16_t locate) noexcept {
    auto it = books_.find(locate);
    return it != books_.end() ? &it->second : nullptr;
}

inline const BookBuilder* MultiBook::get(uint16_t locate) const noexcept {
    auto it = books_.find(locate);
    return it != books_.end() ? &it->second : nullptr;
}

inline BookBuilder* MultiBook::get(const std::string& symbol) noexcept {
    auto it = by_name_.find(symbol);
    if (it == by_name_.end()) return nullptr;
    return get(it->second);
}

inline const BookBuilder* MultiBook::get(const std::string& symbol) const noexcept {
    auto it = by_name_.find(symbol);
    if (it == by_name_.end()) return nullptr;
    return get(it->second);
}

inline void MultiBook::on_add_order(const ParsedAddOrder& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_add_order(msg);
}

inline void MultiBook::on_add_order_mpid(const ParsedAddOrderMPID& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_add_order_mpid(msg);
}

inline void MultiBook::on_order_executed(const ParsedOrderExecuted& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_order_executed(msg);
}

inline void MultiBook::on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_order_executed_with_price(msg);
}

inline void MultiBook::on_order_cancel(const ParsedOrderCancel& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_order_cancel(msg);
}

inline void MultiBook::on_order_delete(const ParsedOrderDelete& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_order_delete(msg);
}

inline void MultiBook::on_order_replace(const ParsedOrderReplace& msg) {
    auto* b = get(msg.stock_locate);
    if (b) b->on_order_replace(msg);
}

inline std::optional<std::pair<int64_t,int64_t>>
MultiBook::best_quote(const std::string& symbol) const noexcept {
    const auto* b = get(symbol);
    if (!b || !b->has_two_sided_quote()) return std::nullopt;
    return std::make_pair(b->best_bid(), b->best_ask());
}

inline std::optional<std::pair<int64_t,int64_t>>
MultiBook::best_quote(uint16_t locate) const noexcept {
    const auto* b = get(locate);
    if (!b || !b->has_two_sided_quote()) return std::nullopt;
    return std::make_pair(b->best_bid(), b->best_ask());
}

inline void MultiBook::for_each(std::function<void(uint16_t, BookBuilder&)> fn) {
    for (auto& [loc, book] : books_) fn(loc, book);
}

inline void MultiBook::for_each(std::function<void(uint16_t, const BookBuilder&)> fn) const {
    for (const auto& [loc, book] : books_) fn(loc, book);
}

inline void MultiBook::reset_all() {
    for (auto& [loc, book] : books_) book.reset();
}

inline void MultiBook::prune_empty() {
    for (auto it = books_.begin(); it != books_.end(); ) {
        if (it->second.order_count() == 0) {
            by_name_.erase(it->second.symbol());
            it = books_.erase(it);
        } else {
            ++it;
        }
    }
}

inline std::vector<std::string> MultiBook::symbols() const {
    std::vector<std::string> result;
    result.reserve(books_.size());
    for (const auto& [loc, book] : books_) {
        result.push_back(book.symbol());
    }
    std::sort(result.begin(), result.end());
    return result;
}

inline MultiBook::AggregateStats MultiBook::aggregate_stats() const {
    AggregateStats s{};
    s.total_symbols = books_.size();
    for (const auto& [loc, book] : books_) {
        s.total_add_orders      += book.add_count();
        s.total_executions      += book.execute_count();
        s.total_cancels         += book.cancel_count();
        s.total_deletes         += book.delete_count();
        s.total_replaces        += book.replace_count();
        s.total_errors          += book.error_count();
        s.total_order_volume    += book.total_order_volume();
        s.total_executed_volume += book.total_executed_volume();
    }
    return s;
}

} // namespace book
} // namespace itch

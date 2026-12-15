/**
 * @file Opf_pair_table.h
 * @brief Table over the bus pairs of a grid that holds only the pairs joined by a branch.
 *
 * The OPF has variables and results per bus pair (flows, c_ij, s_ij). They were dense n x n matrices, so the
 * memory grew with the square of the bus count although a grid has a few branches per bus. PairTable stores the
 * entries that were set, row by row and sorted by column; reading a pair that was not set gives T() (0 for a
 * number, a variable without index for opf::Var). Reading is written as for a matrix, t(i, j); writing is
 * t.ref(i, j), which creates the entry.
 */
#ifndef OPF_PAIR_TABLE_H
#define OPF_PAIR_TABLE_H

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace opf {

template <class T>
class PairTable {
public:
    using Row = std::vector<std::pair<int, T>>;   ///< (column, value), sorted by column

    PairTable() = default;
    explicit PairTable(int n) : rows_(static_cast<std::size_t>(n > 0 ? n : 0)) {}

    /// Empty table for n buses (every entry removed).
    void setZero(int n) { rows_.assign(static_cast<std::size_t>(n > 0 ? n : 0), Row()); }

    int rows() const { return static_cast<int>(rows_.size()); }
    int cols() const { return rows(); }

    /// Entries of row i, sorted by column.
    const Row& row(int i) const { return rows_[static_cast<std::size_t>(i)]; }

    bool has(int i, int j) const {
        if (i < 0 || i >= rows()) return false;
        const Row& r = rows_[static_cast<std::size_t>(i)];
        const auto it = lower(r, j);
        return it != r.end() && it->first == j;
    }

    /// Value of the pair (i, j); T() if it was not set.
    const T& operator()(int i, int j) const {
        static const T none{};
        if (i < 0 || i >= rows()) return none;
        const Row& r = rows_[static_cast<std::size_t>(i)];
        const auto it = lower(r, j);
        if (it != r.end() && it->first == j) return it->second;
        return none;
    }

    /// Entry of the pair (i, j) for writing; created with T() if it was not set.
    T& ref(int i, int j) {
        Row& r = rows_[static_cast<std::size_t>(i)];
        auto it = std::lower_bound(r.begin(), r.end(), j, [](const std::pair<int, T>& e, int c) { return e.first < c; });
        if (it == r.end() || it->first != j) it = r.insert(it, std::pair<int, T>(j, T()));
        return it->second;
    }

    /// Sum of the entries of row i.
    T rowSum(int i) const {
        T s{};
        for (const auto& e : row(i)) s += e.second;
        return s;
    }

private:
    static typename Row::const_iterator lower(const Row& r, int j) {
        return std::lower_bound(r.begin(), r.end(), j, [](const std::pair<int, T>& e, int c) { return e.first < c; });
    }
    std::vector<Row> rows_;
};

}   // namespace opf

#endif

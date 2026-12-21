// SPDX-License-Identifier: GPL-3.0-or-later

// A reader of FITS binary tables held in memory, for the FITS answers of the Gaia archive.
// Implemented from the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22), and no
// other source; the sections used:
//
//   3.1, 3.3.2     2880-byte blocks; the data of an HDU are followed by fill up to a block's end
//   4.1.2          keyword records (read with parse_value_field of io/header_text.h)
//   4.4.1.1        the primary header (SIMPLE, BITPIX, NAXIS, NAXISn) and its data size (Eq. 1)
//   4.4.1.2        extension headers (XTENSION, PCOUNT, GCOUNT) and their data size (Eq. 2)
//   5.2, 5.3       big-endian two's-complement integers and IEEE-754 reals; NaN for an undefined
//                  real
//   7.3            the binary table extension: the mandatory keywords (7.3.1: BITPIX = 8,
//                  NAXIS = 2, NAXIS1 bytes a row, NAXIS2 rows, PCOUNT, GCOUNT = 1, TFIELDS,
//                  TFORMn), the other reserved ones that matter here (7.3.2: TTYPEn, compared
//                  without regard to case; TNULLn; TSCALn and TZEROn) and the main data table
//                  (7.3.3: the fields of a row one after the other, of the widths their TFORMn
//                  give; logical values 'T', 'F' and 0 for undefined)
//
// The table read is the first BINTABLE extension of the file. Columns are found by their TTYPEn,
// so that their order does not matter and columns nobody asks for are passed over (any type, of
// the width its TFORMn gives). A column whose values are asked for must hold one value a row of
// type L, B, I, J, K, E or D, unscaled; other columns are refused with a message when asked for.
// Fill after the rows (to the end of the block, or missing) is ignored, as are HDUs after the
// table. Bytes that end before the table's rows do, or before its header does, are an incomplete
// table: an answer cut off on the way, never a short table.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// Why bytes could not be read as a binary table.
class FitsTableError : public std::runtime_error {
  public:
    enum class Kind {
        /// The bytes end before the table does.
        incomplete,
        /// The bytes are not such a table, or one this reader does not read.
        malformed,
    };

    FitsTableError(Kind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    [[nodiscard]] Kind kind() const noexcept { return kind_; }

  private:
    Kind kind_;
};

/// Whether the bytes start as a FITS file must: with the record SIMPLE = T (4.4.1.1).
[[nodiscard]] bool is_fits_file(std::string_view bytes);

/// The first binary table of a FITS file in memory. The bytes must outlive the table.
class FitsTable {
  public:
    struct Column {
        /// TTYPEn without trailing spaces; empty when the column has none.
        std::string name;
        /// The type letter of TFORMn and its repeat count.
        char type = 'A';
        std::uint64_t repeat = 1;
        /// The column's first byte in a row.
        std::size_t offset = 0;
        /// TNULLn, when given.
        std::optional<std::int64_t> null;
        /// TSCALn other than 1 or TZEROn other than 0.
        bool scaled = false;
    };

    /// Reads the headers and checks that the bytes hold every row. Throws FitsTableError.
    explicit FitsTable(std::string_view bytes);

    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }
    [[nodiscard]] std::size_t row_bytes() const noexcept { return row_bytes_; }
    [[nodiscard]] const std::vector<Column>& columns() const noexcept { return columns_; }

    /// The index of the first column whose TTYPEn is the name, case ignored; nothing if none or
    /// if the name is empty.
    [[nodiscard]] std::optional<std::size_t> find(std::string_view name) const;

    /// The index of the column of the name, which must hold one unscaled value a row of one of
    /// the types (letters of TFORMn). Throws FitsTableError (malformed) otherwise.
    [[nodiscard]] std::size_t column(std::string_view name, std::string_view types) const;

    /// The value of a column of type E or D; NaN where it is undefined.
    [[nodiscard]] double real(std::size_t row, std::size_t column) const;
    /// The value of a column of type B, I, J or K; nothing where it equals TNULLn.
    [[nodiscard]] std::optional<std::int64_t> integer(std::size_t row, std::size_t column) const;
    /// The value of a column of type L; nothing where it is undefined (0). Throws FitsTableError
    /// (malformed) for another byte.
    [[nodiscard]] std::optional<bool> logical(std::size_t row, std::size_t column) const;

  private:
    [[nodiscard]] const unsigned char* field(std::size_t row, std::size_t column) const;

    std::string_view data_;
    std::size_t rows_ = 0;
    std::size_t row_bytes_ = 0;
    std::vector<Column> columns_;
};

} // namespace starbench::detail

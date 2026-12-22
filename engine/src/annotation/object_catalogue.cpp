// SPDX-License-Identifier: GPL-3.0-or-later

// The object catalogue of Annotation (starbench/annotation.h): its files, pinned to releases,
// their download and installation by hand, and reading them into objects.
//
// The files and how they are read:
// - OpenNGC (Mattia Verga, https://github.com/mattiaverga/OpenNGC, CC BY-SA 4.0), release
//   v20260501: database_files/NGC.csv and database_files/addendum.csv, text separated by ';' with
//   a header line, whose columns are described in the release's NGC_guide.txt. Each row gives
//   one object: its name (NGC0224, IC0434, B033 for Barnard, C009 for Caldwell, Mel022, ...), its
//   type, J2000 position, axes in arcminutes, position angle (north through east), B and V
//   magnitudes, its Messier number, the NGC and IC numbers of the same object, other
//   identifiers (among them Caldwell's, "C 030") and its common names. Rows of the types Dup
//   (listed again under another number; the master row carries the cross-identification), NonEx
//   (not existing) and Nova are left out, and single stars (*) and double stars (**) unless they
//   have a Messier number or a common name.
// - The IAU Catalog of Star Names (IAU Division C Working Group on Star Names, file IAU-CSN.txt
//   of 2022-04-04 at https://www.pas.rochester.edu/~emamajek/WGSN/): one star per line, the
//   ASCII name in the first 18 characters, then designation, Bayer letter, constellation,
//   component, WDS, V magnitude, band, HIP, HD, RA and Dec in degrees (J2000) and the date of
//   adoption.
// - The Bright Star Catalogue, 5th Revised Ed. (D. Hoffleit and W. H. Warren Jr., NASA ADC 1991;
//   VizieR V/50), https://vizier.cfa.harvard.edu/ftp/cats/V/50/ReadMe. The archive catalog.gz
//   is byte-identical to the former download. Keep its local name ybsc5.gz. Fixed columns as
//   its ReadMe gives them: HR (bytes 1-4), the Bayer and Flamsteed name (5-14: Flamsteed number
//   5-7, Greek letter 8-10, its index 11, constellation 12-14), J2000 position (76-90) and V
//   (103-107). Stars without a Bayer or Flamsteed designation are left out unless the IAU names
//   them; a name of the IAU goes to the star with its HR number, and a named star without one
//   is taken from the IAU's line.
//
// OpenNGC's common names are tidied (common_name_text in annotation/scene.h: no leading "the",
// Greek letters for Bayer abbreviations), and a few of its entries are corrected by the table
// `corrections` below, each with its reason. Of its other identifiers those of the optional sets
// (Sharpless, LBN, UGC, Arp, Hickson, PN G) are kept as other designations, by which the objects
// of a set find theirs (annotation/catalogue_sets.h).

#include "annotation/catalogue_sets.h"
#include "annotation/constellations.h"
#include "annotation/scene.h"
#include "annotation/text_numbers.h"
#include "catalogue/gaia_bulk.h"
#include "external/sha256.h"
#include "text/number_text.h"

#include <starbench/annotation.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <sstream>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace starbench {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

const std::vector<ObjectCatalogueFile>& files() {
    static const std::vector<ObjectCatalogueFile> list{
        {"NGC.csv", "OpenNGC, release v20260501: the NGC and IC objects",
         "https://raw.githubusercontent.com/mattiaverga/OpenNGC/v20260501/database_files/NGC.csv",
         "raw.githubusercontent.com", 3876288,
         "840fe0c9ee1332e551b2e722a0e92726cd7b157914a3d2177602832aadd3aa9e",
         "CC BY-SA 4.0 (Creative Commons Attribution-ShareAlike 4.0 International)",
         "OpenNGC by Mattia Verga, https://github.com/mattiaverga/OpenNGC"},
        {"addendum.csv", "OpenNGC, release v20260501: objects outside NGC and IC",
         "https://raw.githubusercontent.com/mattiaverga/OpenNGC/v20260501/database_files/"
         "addendum.csv",
         "raw.githubusercontent.com", 17484,
         "1d8f0914e643ada325a5a94d88d8fefad6a4937a2f77cc34f21483af22b11983",
         "CC BY-SA 4.0 (Creative Commons Attribution-ShareAlike 4.0 International)",
         "OpenNGC by Mattia Verga, https://github.com/mattiaverga/OpenNGC"},
        {"IAU-CSN.txt", "IAU Catalog of Star Names, edition of 2022-04-04",
         "https://www.pas.rochester.edu/~emamajek/WGSN/IAU-CSN.txt", "www.pas.rochester.edu", 71800,
         "84fac0c90f1b19abc491c2793469e0caa7b003ad1bc93a790ca41147010d0eb0",
         "the names are free to use (IAU Working Group on Star Names); the file is released "
         "under Creative Commons Attribution, as its header says",
         "IAU Catalog of Star Names, IAU Working Group on Star Names"},
        {"ybsc5.gz", "Bright Star Catalogue, 5th Revised Ed. (VizieR V/50, catalog.gz)",
         "https://vizier.cfa.harvard.edu/ftp/cats/V/50/catalog.gz", "vizier.cfa.harvard.edu",
         573921, "3dc44b1e90be8fbe5bcc7656032560f51275f985c7e3f783c9028e1838ec7bed",
         "no licence is stated (NASA Astronomical Data Center, 1991)",
         "Bright Star Catalogue, 5th Revised Ed., D. Hoffleit and W. H. Warren Jr. (1991)"},
    };
    return list;
}

#if defined(_WIN32)
std::filesystem::path environment_path(const wchar_t* name) {
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(name);
#else
    wchar_t* found = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&found, &size, name) != 0) {
        return {};
    }
    const std::unique_ptr<wchar_t, decltype(&std::free)> owner(found, &std::free);
#endif
    return found != nullptr ? std::filesystem::path(found) : std::filesystem::path();
}
#else
std::filesystem::path environment_path(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
}
#endif

std::mutex& folder_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::filesystem::path& chosen_folder() {
    static std::filesystem::path folder;
    return folder;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw CatalogueError("Cannot read " + path.string() + ".");
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (!stream && !stream.eof()) {
        throw CatalogueError("Cannot read " + path.string() + ".");
    }
    return buffer.str();
}

/// The identity of a file as it lies on disk, so that its checksum is computed once.
struct FileStamp {
    std::uintmax_t size = 0;
    std::filesystem::file_time_type time;

    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

std::optional<FileStamp> stamp_of(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        return std::nullopt;
    }
    const auto time = std::filesystem::last_write_time(path, error);
    if (error) {
        return std::nullopt;
    }
    return FileStamp{size, time};
}

/// Whether the file at the path is the catalogue file, unchanged; the answer is remembered per
/// path while the file's size and time stay.
bool file_matches(const std::filesystem::path& path, const ObjectCatalogueFile& file) {
    const auto stamp = stamp_of(path);
    if (!stamp || stamp->size != file.bytes) {
        return false;
    }
    static std::mutex mutex;
    static std::map<std::string, std::pair<FileStamp, bool>> known;
    {
        const std::lock_guard lock(mutex);
        const auto found = known.find(path.string());
        if (found != known.end() && found->second.first == *stamp) {
            return found->second.second;
        }
    }
    bool matches = false;
    try {
        matches = detail::sha256_hex(read_file(path)) == file.sha256;
    } catch (const CatalogueError&) {
        matches = false;
    }
    const std::lock_guard lock(mutex);
    known[path.string()] = {*stamp, matches};
    return matches;
}

/// Writes the bytes into the folder under the name, through a temporary file that is renamed,
/// so that a file of the catalogue is never seen half written.
void store_file(const std::filesystem::path& folder, const std::string& name,
                std::string_view bytes) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) {
        throw CatalogueError("Cannot make the folder " + folder.string() + ": " + error.message() +
                             ".");
    }
    const std::filesystem::path target = folder / name;
    const std::filesystem::path temporary = folder / (name + ".part");
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!stream) {
            throw CatalogueError("Cannot write " + temporary.string() + ".");
        }
    }
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw CatalogueError("Cannot write " + target.string() + ".");
    }
}

std::string megabytes(std::uint64_t bytes) {
    return bytes >= 1000000 ? detail::fixed_text(static_cast<double>(bytes) / 1e6, 1) + " MB"
                            : detail::fixed_text(static_cast<double>(bytes) / 1e3, 0) + " kB";
}

// --- Reading the files ------------------------------------------------------------------------

std::vector<std::string_view> split(std::string_view line, char separator) {
    std::vector<std::string_view> fields;
    std::size_t from = 0;
    while (true) {
        const std::size_t at = line.find(separator, from);
        fields.push_back(line.substr(from, at - from));
        if (at == std::string_view::npos) {
            return fields;
        }
        from = at + 1;
    }
}

std::string_view strip(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

double real_or_nan(std::string_view text) {
    const auto value = detail::parse_real(strip(text));
    return value ? *value : std::numeric_limits<double>::quiet_NaN();
}

/// "00:42:44.35" (hours or degrees, minutes, seconds) with an optional sign, in units.
std::optional<double> sexagesimal(std::string_view text) {
    text = strip(text);
    double sign = 1.0;
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
        sign = text.front() == '-' ? -1.0 : 1.0;
        text.remove_prefix(1);
    }
    const auto parts = split(text, ':');
    if (parts.size() != 3) {
        return std::nullopt;
    }
    const auto a = detail::parse_real(parts[0]);
    const auto b = detail::parse_real(parts[1]);
    const auto c = detail::parse_real(parts[2]);
    if (!a || !b || !c) {
        return std::nullopt;
    }
    return sign * (*a + *b / 60.0 + *c / 3600.0);
}

/// A designation from OpenNGC's name: the catalogue's letters, a space, the number without its
/// leading zeros and what follows it ("NGC0224" gives "NGC 224", "IC0080 NED01" "IC 80 NED01",
/// "ESO056-115" "ESO 56-115", "Cl399" "Cr 399").
std::string designation_of(std::string_view name) {
    std::size_t letters = 0;
    while (letters < name.size() && std::isalpha(static_cast<unsigned char>(name[letters])) != 0) {
        ++letters;
    }
    std::string prefix(name.substr(0, letters));
    std::string_view rest = name.substr(letters);
    while (rest.size() > 1 && rest.front() == '0' &&
           std::isdigit(static_cast<unsigned char>(rest[1])) != 0) {
        rest.remove_prefix(1);
    }
    if (prefix == "Cl") {
        prefix = "Cr"; // Collinder
    }
    return rest.empty() ? prefix : prefix + " " + std::string(rest);
}

std::string number_without_zeros(std::string_view digits) {
    digits = strip(digits);
    while (digits.size() > 1 && digits.front() == '0') {
        digits.remove_prefix(1);
    }
    return std::string(digits);
}

std::optional<SkyObjectKind> openngc_kind(std::string_view type) {
    static const std::map<std::string_view, SkyObjectKind> kinds{
        {"G", SkyObjectKind::galaxy},
        {"GPair", SkyObjectKind::galaxy_group},
        {"GTrpl", SkyObjectKind::galaxy_group},
        {"GGroup", SkyObjectKind::galaxy_group},
        {"OCl", SkyObjectKind::open_cluster},
        {"*Ass", SkyObjectKind::open_cluster},
        {"GCl", SkyObjectKind::globular_cluster},
        {"Cl+N", SkyObjectKind::cluster_nebula},
        {"PN", SkyObjectKind::planetary_nebula},
        {"HII", SkyObjectKind::emission_nebula},
        {"EmN", SkyObjectKind::emission_nebula},
        {"Neb", SkyObjectKind::nebula},
        {"RfN", SkyObjectKind::reflection_nebula},
        {"DrkN", SkyObjectKind::dark_nebula},
        {"SNR", SkyObjectKind::supernova_remnant},
        {"*", SkyObjectKind::other},
        {"**", SkyObjectKind::other},
        {"Other", SkyObjectKind::other},
    };
    const auto found = kinds.find(type);
    return found == kinds.end() ? std::nullopt : std::optional(found->second);
}

void read_openngc(std::string_view text, std::string_view file, std::vector<SkyObject>& objects) {
    std::map<std::string, std::size_t> column;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        const auto fields = split(line, ';');
        if (column.empty()) {
            for (std::size_t i = 0; i < fields.size(); ++i) {
                column[std::string(fields[i])] = i;
            }
            for (const char* needed :
                 {"Name", "Type", "RA", "Dec", "Const", "MajAx", "MinAx", "PosAng", "B-Mag",
                  "V-Mag", "M", "NGC", "IC", "Identifiers", "Common names"}) {
                if (column.count(needed) == 0) {
                    throw CatalogueError(std::string(file) + " lacks the column " + needed +
                                         " that OpenNGC's files have.");
                }
            }
            continue;
        }
        const auto field = [&](const char* name) {
            const std::size_t index = column.at(name);
            return index < fields.size() ? strip(fields[index]) : std::string_view();
        };
        const std::string_view type = field("Type");
        const auto kind = openngc_kind(type);
        if (!kind) {
            continue; // Dup, NonEx, Nova
        }
        const auto ra = sexagesimal(field("RA"));
        const auto dec = sexagesimal(field("Dec"));
        if (!ra || !dec) {
            continue; // a few rows of the addendum have no position
        }
        SkyObject object;
        object.kind = *kind;
        object.designation = designation_of(field("Name"));
        object.position = {*ra * 15.0, *dec};
        object.major = real_or_nan(field("MajAx"));
        object.minor = real_or_nan(field("MinAx"));
        object.position_angle = real_or_nan(field("PosAng"));
        object.magnitude = real_or_nan(field("V-Mag"));
        if (!std::isfinite(object.magnitude)) {
            object.magnitude = real_or_nan(field("B-Mag"));
        }
        object.constellation = std::string(field("Const"));
        if (object.constellation == "Se1" || object.constellation == "Se2") {
            object.constellation = "Ser";
        }
        if (const std::string_view messier = field("M"); !messier.empty()) {
            object.other_designations.push_back("M " + number_without_zeros(messier));
        }
        for (const std::string_view identifier : split(field("Identifiers"), ',')) {
            const std::string_view id = strip(identifier);
            // Caldwell: "C 030".
            if (id.size() > 2 && id.substr(0, 2) == "C " &&
                std::all_of(id.begin() + 2, id.end(),
                            [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
                object.other_designations.push_back("C " + number_without_zeros(id.substr(2)));
            }
            // Those of the optional sets: "SH 2-155", "LBN 529", "UGC 00123", "Arp 311",
            // "HCG079", "PN G138.8+02.8".
            if (id.starts_with("SH 2-") || id.starts_with("LBN ") || id.starts_with("UGC ") ||
                id.starts_with("Arp ") || id.starts_with("HCG")) {
                object.other_designations.push_back(detail::annotation::normalised_designation(id));
            } else if (id.starts_with("PN G")) {
                object.other_designations.emplace_back(id);
            }
        }
        if (const std::string_view ngc = field("NGC"); !ngc.empty()) {
            for (const std::string_view number : split(ngc, ',')) {
                object.other_designations.push_back("NGC " + number_without_zeros(number));
            }
        }
        if (const std::string_view ic = field("IC"); !ic.empty()) {
            for (const std::string_view number : split(ic, ',')) {
                object.other_designations.push_back("IC " + number_without_zeros(number));
            }
        }
        const std::string_view names = field("Common names");
        object.name = detail::annotation::common_name_text(names.substr(0, names.find(',')));
        if ((type == "*" || type == "**") && object.name.empty() &&
            std::none_of(object.other_designations.begin(), object.other_designations.end(),
                         [](const std::string& d) { return d.rfind("M ", 0) == 0; })) {
            continue;
        }
        objects.push_back(std::move(object));
    }
    if (column.empty()) {
        throw CatalogueError(std::string(file) + " is empty.");
    }
}

/// Greek letters of Bayer designations by the abbreviations of the catalogues.
std::string greek_letter(std::string_view abbreviation) {
    static const std::map<std::string_view, std::string_view> letters{
        {"alf", "α"}, {"alp", "α"}, {"bet", "β"}, {"gam", "γ"}, {"del", "δ"}, {"eps", "ε"},
        {"zet", "ζ"}, {"eta", "η"}, {"tet", "θ"}, {"the", "θ"}, {"iot", "ι"}, {"kap", "κ"},
        {"lam", "λ"}, {"mu", "μ"},  {"nu", "ν"},  {"ksi", "ξ"}, {"xi", "ξ"},  {"omi", "ο"},
        {"pi", "π"},  {"rho", "ρ"}, {"sig", "σ"}, {"tau", "τ"}, {"ups", "υ"}, {"phi", "φ"},
        {"chi", "χ"}, {"psi", "ψ"}, {"ome", "ω"}};
    std::string lower;
    for (const char c : abbreviation) {
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const auto found = letters.find(lower);
    return found == letters.end() ? std::string() : std::string(found->second);
}

std::string superscript(char digit) {
    switch (digit) {
    case '1':
        return "¹";
    case '2':
        return "²";
    case '3':
        return "³";
    default:
        return digit >= '4' && digit <= '9'
                   ? std::string(1, '\xE2') + "\x81" + static_cast<char>('\xB4' + (digit - '4'))
                   : std::string();
    }
}

struct StarName {
    std::string name;
    std::string designation;
    SkyPosition position;
    double magnitude = std::numeric_limits<double>::quiet_NaN();
    std::string constellation;
    std::string bayer;
};

/// The names of the IAU by HR number, and the named stars without one.
std::pair<std::map<int, StarName>, std::vector<StarName>> read_star_names(std::string_view text) {
    std::map<int, StarName> by_hr;
    std::vector<StarName> others;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.empty() || line.front() == '#' || line.front() == '$' || line.size() < 40) {
            continue;
        }
        std::vector<std::string_view> tokens;
        for (std::string_view token : split(line, ' ')) {
            if (!strip(token).empty()) {
                tokens.push_back(strip(token));
            }
        }
        // From the end: ... ID ID Con # WDS mag bnd HIP HD RA Dec Date [Notes].
        std::size_t date = tokens.size();
        for (std::size_t i = tokens.size(); i-- > 0;) {
            if (tokens[i].size() == 10 && tokens[i][4] == '-' && tokens[i][7] == '-') {
                date = i;
                break;
            }
        }
        if (date == tokens.size() || date < 13) {
            continue;
        }
        StarName star;
        star.name = std::string(strip(line.substr(0, 18)));
        const auto ra = detail::parse_real(tokens[date - 2]);
        const auto dec = detail::parse_real(tokens[date - 1]);
        if (!ra || !dec || star.name.empty()) {
            continue;
        }
        star.position = {*ra, *dec};
        star.magnitude = real_or_nan(tokens[date - 6]);
        star.constellation = std::string(tokens[date - 9]);
        const std::string_view id = tokens[date - 11];
        if (id != "_") {
            std::string letters;
            std::string index;
            for (const char c : id) {
                (std::isdigit(static_cast<unsigned char>(c)) != 0 ? index : letters) += c;
            }
            const std::string greek = greek_letter(letters);
            if (!greek.empty()) {
                star.bayer = greek;
                if (!index.empty()) {
                    star.bayer += superscript(index.back());
                }
            } else if (letters.empty()) {
                star.bayer = number_without_zeros(index); // Flamsteed
            } else {
                star.bayer = std::string(id); // a variable star's letters
            }
        }
        // The designation column: from after the names to the ID column.
        const std::string_view designation = tokens[date - 12];
        const std::string_view before = tokens[date - 13];
        star.designation = before == "HR" || before == "HD" || before == "GJ" || before == "HIP"
                               ? std::string(before) + " " + std::string(designation)
                               : std::string(designation);
        if (before == "HR") {
            if (const auto hr = detail::parse_integer(designation)) {
                by_hr[static_cast<int>(*hr)] = std::move(star);
                continue;
            }
        }
        others.push_back(std::move(star));
    }
    return {std::move(by_hr), std::move(others)};
}

std::string gunzip(std::string_view bytes, std::string_view name = "ybsc5.gz") {
    std::string text;
    detail::GzipDecoder decoder;
    decoder.add(bytes, [&](std::string_view piece) { text.append(piece); });
    if (!decoder.finished()) {
        throw CatalogueError(std::string(name) + " ends before its end.");
    }
    return text;
}

void read_stars(std::string_view bright_stars, std::string_view names,
                std::vector<SkyObject>& objects) {
    auto [named, other_names] = read_star_names(names);
    std::size_t start = 0;
    while (start < bright_stars.size()) {
        std::size_t end = bright_stars.find('\n', start);
        if (end == std::string_view::npos) {
            end = bright_stars.size();
        }
        const std::string_view line = bright_stars.substr(start, end - start);
        start = end + 1;
        if (line.size() < 107) {
            continue;
        }
        const auto hr = detail::parse_integer(strip(line.substr(0, 4)));
        const auto ra_h = detail::parse_real(strip(line.substr(75, 2)));
        const auto ra_m = detail::parse_real(strip(line.substr(77, 2)));
        const auto ra_s = detail::parse_real(strip(line.substr(79, 4)));
        const auto dec_d = detail::parse_real(strip(line.substr(84, 2)));
        const auto dec_m = detail::parse_real(strip(line.substr(86, 2)));
        const auto dec_s = detail::parse_real(strip(line.substr(88, 2)));
        if (!hr || !ra_h || !ra_m || !ra_s || !dec_d || !dec_m || !dec_s) {
            continue; // the novae and galaxies kept for the numbering have no position
        }
        const double sign = line[83] == '-' ? -1.0 : 1.0;
        SkyObject star;
        star.kind = SkyObjectKind::star;
        star.position = {(*ra_h + *ra_m / 60.0 + *ra_s / 3600.0) * 15.0,
                         sign * (*dec_d + *dec_m / 60.0 + *dec_s / 3600.0)};
        star.magnitude = real_or_nan(line.substr(102, 5));
        const std::string_view flamsteed = strip(line.substr(4, 3));
        const std::string_view letter = strip(line.substr(7, 3));
        const char index = line[10];
        star.constellation = std::string(strip(line.substr(11, 3)));
        std::string bayer;
        if (!letter.empty()) {
            bayer = greek_letter(letter);
            if (!bayer.empty() && index != ' ') {
                bayer += superscript(index);
            }
        }
        if (bayer.empty() && !flamsteed.empty()) {
            bayer = std::string(flamsteed);
        }
        const auto name = named.find(static_cast<int>(*hr));
        if (bayer.empty() && name == named.end()) {
            continue;
        }
        star.designation =
            bayer.empty() ? "HR " + std::to_string(*hr) : bayer + " " + star.constellation;
        star.other_designations.push_back("HR " + std::to_string(*hr));
        if (name != named.end()) {
            star.name = name->second.name;
            named.erase(name);
        }
        objects.push_back(std::move(star));
    }
    // Named stars whose HR number the Bright Star Catalogue lacks, and those without one.
    for (auto& [hr, star] : named) {
        other_names.push_back(std::move(star));
    }
    for (StarName& star : other_names) {
        SkyObject object;
        object.kind = SkyObjectKind::star;
        object.position = star.position;
        object.magnitude = star.magnitude;
        object.constellation = star.constellation;
        object.name = star.name;
        object.designation =
            star.bayer.empty() ? star.designation : star.bayer + " " + star.constellation;
        if (!star.bayer.empty() && star.designation != object.designation) {
            object.other_designations.push_back(star.designation);
        }
        objects.push_back(std::move(object));
    }
}

std::vector<SkyObject> read_catalogue(const std::filesystem::path& folder,
                                      std::span<const std::string> sets) {
    const std::string bright_stars = gunzip(read_file(folder / "ybsc5.gz"));
    std::vector<SkyObject> objects =
        read_object_catalogue(read_file(folder / "NGC.csv"), read_file(folder / "addendum.csv"),
                              read_file(folder / "IAU-CSN.txt"), bright_stars);
    std::map<int, SkyPosition> stars_by_hd;
    for (const std::string& identifier : sets) {
        const ObjectCatalogueSet* set = find_object_catalogue_set(identifier);
        if (set == nullptr || !set->objects) {
            continue;
        }
        if (identifier == "vdb" && stars_by_hd.empty()) {
            stars_by_hd = detail::annotation::bright_stars_by_hd(bright_stars);
        }
        std::vector<std::string> texts;
        for (const ObjectCatalogueFile& file : set->files) {
            const std::string bytes = read_file(folder / file.name);
            texts.push_back(file.name.ends_with(".gz") ? gunzip(bytes, file.name) : bytes);
        }
        detail::annotation::cross_identify(
            objects, detail::annotation::read_catalogue_set(identifier, texts, stars_by_hd),
            detail::annotation::set_precision(identifier));
    }
    return objects;
}

/// The files of the catalogue and of every optional set.
std::vector<ObjectCatalogueFile> every_file() {
    std::vector<ObjectCatalogueFile> list(files().begin(), files().end());
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        list.insert(list.end(), set.files.begin(), set.files.end());
    }
    return list;
}

/// Throws CatalogueError where the folder lacks files of the set, saying how to fetch them.
void require_set(const std::filesystem::path& folder, const ObjectCatalogueSet& set) {
    const ObjectCatalogueState state = object_catalogue_state(folder, set.files);
    if (state.complete()) {
        return;
    }
    std::string missing;
    for (std::size_t i = 0; i < set.files.size(); ++i) {
        if (!state.present[i]) {
            missing += (missing.empty() ? "" : ", ") + set.files[i].name;
        }
    }
    throw CatalogueError(
        "The catalogue \"" + set.title + "\" (" + set.identifier + ") is not stored" +
        (folder.empty() ? std::string() : " in " + folder.string()) + " (missing: " + missing +
        "). Fetch it once: in the program from the window of Annotation, on the command line "
        "with 'starbench-cli objects download --set " +
        set.identifier + "', in Python with starbench.download_object_catalogue(sets=[\"" +
        set.identifier +
        "\"]), or give the files by hand with 'starbench-cli objects install "
        "<file>...'.");
}

/// A correction of an entry of OpenNGC: its common name (unless keep_name), its size in
/// arcminutes where above 0, and its kind where one is given.
struct Correction {
    std::string_view designation;
    bool keep_name;
    std::string_view name;
    double size;
    std::optional<SkyObjectKind> kind = std::nullopt;
};

constexpr std::array<Correction, 5> corrections{{
    // OpenNGC names IC 434 "Flame Nebula" first; atlases give that name to NGC 2024, and IC 434
    // is the glowing strip behind the Horsehead without a name of its own.
    {"IC 434", false, "", 0.0},
    // The Flame Nebula, which OpenNGC lists without a name.
    {"NGC 2024", false, "Flame Nebula", 0.0},
    // OpenNGC gives IC 349 (Barnard's Merope Nebula) 25.7', the size of the Merope Nebula around
    // it; IC 349 itself is a small knot half a minute of arc from Merope, under an arcminute.
    {"IC 349", true, "", 0.5},
    // The nebulae of the Pleiades are dust that scatters the light of the cluster's stars:
    // reflection nebulae. OpenNGC lists the Maia Nebula as an HII region, which made the middle
    // of the Pleiades an emission nebula, and the Merope Nebula without a kind.
    {"NGC 1432", true, "", 0.0, SkyObjectKind::reflection_nebula},
    {"NGC 1435", true, "", 0.0, SkyObjectKind::reflection_nebula},
}};

void correct(std::vector<SkyObject>& objects) {
    for (SkyObject& object : objects) {
        for (const Correction& correction : corrections) {
            if (object.designation != correction.designation) {
                continue;
            }
            if (!correction.keep_name) {
                object.name = std::string(correction.name);
            }
            if (correction.size > 0.0) {
                object.major = correction.size;
                object.minor = correction.size;
            }
            if (correction.kind) {
                object.kind = *correction.kind;
            }
        }
    }
}

std::array<double, 3> unit_vector(const SkyPosition& position) {
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

} // namespace

std::span<const ObjectCatalogueFile> object_catalogue_files() { return files(); }

std::vector<SkyObject> read_object_catalogue(std::string_view ngc, std::string_view addendum,
                                             std::string_view star_names,
                                             std::string_view bright_stars) {
    std::vector<SkyObject> objects;
    read_openngc(ngc, "NGC.csv", objects);
    read_openngc(addendum, "addendum.csv", objects);
    correct(objects);
    read_stars(bright_stars, star_names, objects);
    return objects;
}

std::filesystem::path standard_object_catalogue_folder() {
#if defined(_WIN32)
    const std::filesystem::path chosen = environment_path(L"STARBENCH_OBJECT_CATALOGUE");
#else
    const std::filesystem::path chosen = environment_path("STARBENCH_OBJECT_CATALOGUE");
#endif
    if (!chosen.empty()) {
        return chosen;
    }
    const std::filesystem::path cache = standard_catalogue_cache_folder();
    return cache.empty() ? cache : cache.parent_path() / "objects";
}

std::filesystem::path object_catalogue_folder() {
    {
        const std::lock_guard lock(folder_mutex());
        if (!chosen_folder().empty()) {
            return chosen_folder();
        }
    }
    return standard_object_catalogue_folder();
}

void set_object_catalogue_folder(std::filesystem::path folder) {
    const std::lock_guard lock(folder_mutex());
    chosen_folder() = std::move(folder);
}

bool ObjectCatalogueState::complete() const noexcept {
    return std::all_of(present.begin(), present.end(), [](bool p) { return p; });
}

ObjectCatalogueState object_catalogue_state(const std::filesystem::path& folder) {
    return object_catalogue_state(folder, files());
}

ObjectCatalogueState object_catalogue_state(const std::filesystem::path& folder,
                                            std::span<const ObjectCatalogueFile> list) {
    ObjectCatalogueState state;
    for (const ObjectCatalogueFile& file : list) {
        const bool present = !folder.empty() && file_matches(folder / file.name, file);
        state.present.push_back(present);
        state.missing_bytes += present ? 0 : file.bytes;
    }
    return state;
}

void download_object_catalogue(const std::filesystem::path& folder, HttpTransport& transport,
                               const ObjectCatalogueControl& control) {
    download_object_catalogue(folder, transport, control, files());
}

void download_object_catalogue(const std::filesystem::path& folder, HttpTransport& transport,
                               const ObjectCatalogueControl& control,
                               std::span<const ObjectCatalogueFile> list) {
    if (folder.empty()) {
        throw CatalogueError("There is no folder for the object catalogue: the cache location "
                             "of this computer cannot be determined.");
    }
    if (!transport.fetches_files()) {
        throw CatalogueError("This connection cannot fetch files.");
    }
    const ObjectCatalogueState state = object_catalogue_state(folder, list);
    std::uint64_t arrived_before = 0;
    const std::uint64_t total = state.missing_bytes;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const ObjectCatalogueFile& file = list[i];
        if (state.present[i]) {
            continue;
        }
        if (control.cancel != nullptr && control.cancel->load()) {
            throw CatalogueCancelled();
        }
        if (control.messages) {
            control.messages("Fetching " + file.name + " (" + megabytes(file.bytes) + ", " +
                             file.title + ") from " + file.host + ".");
        }
        HttpPartRequest request;
        request.url = file.url;
        request.first = 0;
        request.length = file.bytes;
        detail::set_part_limits(request);
        const HttpPartResponse response =
            transport.get_part(request, control.cancel, [&](const TransferProgress& received) {
                if (control.progress) {
                    control.progress(arrived_before + std::min(received.received, file.bytes),
                                     total);
                }
            });
        if (response.status != 200 && response.status != 206) {
            throw CatalogueError(file.host + " answered the request for " + file.name +
                                 " with HTTP " + std::to_string(response.status) +
                                 "; nothing of it was kept.");
        }
        if (response.body.size() != file.bytes) {
            throw CatalogueError(file.name + " from " + file.host + " has " +
                                 std::to_string(response.body.size()) + " bytes, not the " +
                                 std::to_string(file.bytes) +
                                 " of the release Starbench expects; it was not kept.");
        }
        const std::string digest = detail::sha256_hex(response.body);
        if (digest != file.sha256) {
            throw CatalogueError(file.name + " from " + file.host + " has the SHA-256 " + digest +
                                 ", not the " + file.sha256 +
                                 " of the release Starbench expects, so it was refused and not "
                                 "kept.");
        }
        store_file(folder, file.name, response.body);
        arrived_before += file.bytes;
        if (control.progress) {
            control.progress(arrived_before, total);
        }
    }
}

std::vector<std::string>
install_object_catalogue_files(const std::filesystem::path& folder,
                               std::span<const std::filesystem::path> paths) {
    return install_object_catalogue_files(folder, paths, every_file());
}

std::vector<std::string>
install_object_catalogue_files(const std::filesystem::path& folder,
                               std::span<const std::filesystem::path> paths,
                               std::span<const ObjectCatalogueFile> list) {
    if (folder.empty()) {
        throw CatalogueError("There is no folder for the object catalogue: the cache location "
                             "of this computer cannot be determined.");
    }
    std::vector<std::string> installed;
    for (const std::filesystem::path& path : paths) {
        const std::string bytes = read_file(path);
        const std::string digest = detail::sha256_hex(bytes);
        const auto found =
            std::find_if(list.begin(), list.end(),
                         [&](const ObjectCatalogueFile& f) { return f.sha256 == digest; });
        if (found == list.end()) {
            std::string expected;
            for (const ObjectCatalogueFile& file : list) {
                expected += "\n  " + file.name + " (" + std::to_string(file.bytes) + " bytes, " +
                            file.url + ")";
            }
            throw CatalogueError(path.string() +
                                 " is none of the files of the object catalogue (its SHA-256 " +
                                 digest + " is none of theirs). The files are:" + expected);
        }
        store_file(folder, found->name, bytes);
        installed.push_back(found->name);
    }
    return installed;
}

ObjectCatalogue::ObjectCatalogue(std::vector<SkyObject> objects, std::vector<std::string> sets)
    : objects_(std::move(objects)), sets_(std::move(sets)) {}

std::vector<SkyObject> ObjectCatalogue::objects_in_cone(const SkyPosition& centre,
                                                        double radius) const {
    const auto c = unit_vector(centre);
    const double limit = std::cos(std::min(radius, 180.0) * degree);
    std::vector<SkyObject> found;
    for (const SkyObject& object : objects_) {
        const auto u = unit_vector(object.position);
        if (u[0] * c[0] + u[1] * c[1] + u[2] * c[2] >= limit) {
            found.push_back(object);
        }
    }
    return found;
}

std::shared_ptr<const ObjectCatalogue> open_object_catalogue(const std::filesystem::path& folder,
                                                             std::span<const std::string> given) {
    std::string named;
    for (const std::string& identifier : given) {
        named += identifier + ",";
    }
    const std::vector<std::string> sets = object_catalogue_set_list(named);
    const ObjectCatalogueState state = object_catalogue_state(folder);
    if (!state.complete()) {
        std::string missing;
        for (std::size_t i = 0; i < files().size(); ++i) {
            if (!state.present[i]) {
                missing += (missing.empty() ? "" : ", ") + files()[i].name;
            }
        }
        throw CatalogueError(
            "The object catalogue is not installed" +
            (folder.empty() ? std::string() : " in " + folder.string()) + " (missing: " + missing +
            "). Download it once: in the program from the window of Annotation, on the command "
            "line with 'starbench-cli objects download', in Python with "
            "starbench.download_object_catalogue(), or give the files by hand with "
            "'starbench-cli objects install <file>...'.");
    }
    std::vector<ObjectCatalogueFile> used(files().begin(), files().end());
    std::string key = folder.string();
    for (const std::string& identifier : sets) {
        const ObjectCatalogueSet& set = *find_object_catalogue_set(identifier);
        require_set(folder, set);
        used.insert(used.end(), set.files.begin(), set.files.end());
        key += "\n" + identifier;
    }
    static std::mutex mutex;
    static std::map<std::string, std::pair<std::vector<std::optional<FileStamp>>,
                                           std::shared_ptr<const ObjectCatalogue>>>
        known;
    std::vector<std::optional<FileStamp>> stamps;
    for (const ObjectCatalogueFile& file : used) {
        stamps.push_back(stamp_of(folder / file.name));
    }
    const std::lock_guard lock(mutex);
    auto& entry = known[key];
    if (!entry.second || entry.first != stamps) {
        entry = {stamps,
                 std::make_shared<const ObjectCatalogue>(read_catalogue(folder, sets), sets)};
    }
    return entry.second;
}

std::string field_object_list(const ObjectCatalogue& catalogue, const WorldCoordinates& solution,
                              std::size_t width, std::size_t height) {
    // A quarter of the radius more covers the corners of the picture after any rotation about
    // its centre, and an object whose outline reaches in from outside.
    const double radius = solution.field_radius(width, height) * 1.25 + 0.05;
    std::vector<SkyObject> objects =
        catalogue.objects_in_cone(solution.field_centre(width, height), radius);
    std::string header;
    for (const std::string& set : catalogue.sets()) {
        header += (header.empty() ? "# catalogues: " : ", ") + set;
    }
    if (!header.empty()) {
        header += '\n';
    }
    std::string text = header + write_sky_object_list(objects);
    if (text.size() <= maximum_object_list_length) {
        return text;
    }
    // Too many for one text: the most important, in the catalogue's order. Stars count by their
    // brightness, as objects of about a degree per magnitude above 7.
    const auto known = [](const SkyObject& object) {
        const auto listed = [&](std::string_view prefix) {
            const auto starts = [&](const std::string& name) { return name.starts_with(prefix); };
            return starts(object.designation) ||
                   std::any_of(object.other_designations.begin(), object.other_designations.end(),
                               starts);
        };
        return !object.name.empty() || listed("M ") || listed("C ");
    };
    const auto size = [](const SkyObject& object) {
        if (object.kind == SkyObjectKind::star) {
            return std::isfinite(object.magnitude) ? 60.0 * (7.0 - object.magnitude) : 0.0;
        }
        return std::isfinite(object.major) ? object.major : 0.0;
    };
    std::vector<std::size_t> order(objects.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const bool known_a = known(objects[a]);
        const bool known_b = known(objects[b]);
        if (known_a != known_b) {
            return known_a;
        }
        return size(objects[a]) > size(objects[b]);
    });
    std::vector<bool> kept(objects.size(), false);
    std::size_t length = header.size();
    for (const std::size_t i : order) {
        const std::size_t line = write_sky_object_list(std::span(&objects[i], 1)).size();
        if (length + line > maximum_object_list_length) {
            break;
        }
        length += line;
        kept[i] = true;
    }
    std::vector<SkyObject> chosen;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        if (kept[i]) {
            chosen.push_back(std::move(objects[i]));
        }
    }
    return header + write_sky_object_list(chosen);
}

std::string object_catalogue_credit(std::span<const std::string> sets) {
    std::string credit = "Objects: OpenNGC (M. Verga, CC BY-SA 4.0)";
    // The boundaries and the figure lines of the constellations after the stars, in the order of
    // the sets.
    std::string constellations;
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        if (std::find(sets.begin(), sets.end(), set.identifier) == sets.end()) {
            continue;
        }
        if (set.objects) {
            credit += ", " + set.credit;
        } else {
            constellations += "; " + set.credit;
        }
    }
    return credit + "; stars: IAU WGSN, Yale Bright Star Catalogue" + constellations;
}

std::string field_constellation_list(const std::filesystem::path& folder,
                                     const WorldCoordinates& solution, std::size_t width,
                                     std::size_t height) {
    const ObjectCatalogueSet& set = *find_object_catalogue_set(constellation_set_identifier);
    require_set(folder, set);
    static std::mutex mutex;
    static std::map<std::string, std::pair<std::optional<FileStamp>,
                                           std::vector<detail::annotation::ConstellationOutline>>>
        known;
    const std::filesystem::path path = folder / set.files[1].name;
    const auto stamp = stamp_of(path);
    std::vector<detail::annotation::ConstellationOutline> all;
    {
        const std::lock_guard lock(mutex);
        auto& entry = known[path.string()];
        if (entry.second.empty() || entry.first != stamp) {
            entry = {stamp, detail::annotation::read_constellation_boundaries(read_file(path))};
        }
        all = entry.second;
    }
    // The margin of field_object_list; narrower where the text would be too long (a field of
    // many tens of degrees), so that the constellations nearest the middle are kept.
    const SkyPosition centre = solution.field_centre(width, height);
    double radius = solution.field_radius(width, height) * 1.25 + 0.05;
    std::string text = detail::annotation::write_constellation_list(
        detail::annotation::outlines_near(all, centre, radius));
    while (text.size() > maximum_constellation_list_length && radius > 1e-3) {
        radius *= 0.8;
        text = detail::annotation::write_constellation_list(
            detail::annotation::outlines_near(all, centre, radius));
    }
    return text;
}

std::string field_figure_list(const std::filesystem::path& folder, const WorldCoordinates& solution,
                              std::size_t width, std::size_t height) {
    const ObjectCatalogueSet& set = *find_object_catalogue_set(constellation_lines_set_identifier);
    require_set(folder, set);
    static std::mutex mutex;
    static std::map<std::string, std::pair<std::optional<FileStamp>,
                                           std::vector<detail::annotation::ConstellationFigure>>>
        known;
    const std::filesystem::path path = folder / set.files.back().name;
    const auto stamp = stamp_of(path);
    std::vector<detail::annotation::ConstellationFigure> all;
    {
        const std::lock_guard lock(mutex);
        auto& entry = known[path.string()];
        if (entry.second.empty() || entry.first != stamp) {
            entry = {stamp, detail::annotation::read_constellation_lines(read_file(path))};
        }
        all = entry.second;
    }
    // The margin of field_object_list; narrower where the text would be too long.
    const SkyPosition centre = solution.field_centre(width, height);
    double radius = solution.field_radius(width, height) * 1.25 + 0.05;
    std::string text = detail::annotation::write_figure_list(
        detail::annotation::figures_near(all, centre, radius));
    while (text.size() > maximum_figure_list_length && radius > 1e-3) {
        radius *= 0.8;
        text = detail::annotation::write_figure_list(
            detail::annotation::figures_near(all, centre, radius));
    }
    return text.empty() ? std::string(figure_list_none) : text;
}

} // namespace starbench

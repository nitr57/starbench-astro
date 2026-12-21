// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <string_view>

namespace starbench {

class HttpTransport;

inline constexpr std::string_view spcc_revision = "304efb29396e0aaf7a38adb10ef01fc8b236e70d";

/// A verified local snapshot shared by the GUI, CLI and Python. Neither lookup uses the network.
[[nodiscard]] std::filesystem::path spcc_database_file();
[[nodiscard]] bool spcc_database_installed();

/// Fetch the pinned Siril archive after explicit consent for this call.
/// A successful install is available to subsequent curve lookups. Old references remain valid.
/// A failed or cancelled transfer leaves a working installation intact.
void download_spcc_database(HttpTransport& transport, bool consent,
                            const std::atomic<bool>* cancel = nullptr);

} // namespace starbench

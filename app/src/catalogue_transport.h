// SPDX-License-Identifier: GPL-3.0-or-later

// The transport of the star catalogue in the program (starbench/star_catalogue.h): HTTPS with Qt
// Network, which uses the system's TLS and certificates and its proxy settings. A request blocks
// the calling thread (a worker thread of a process; on the thread of the user interface it keeps
// the events going meanwhile) until the answer has come, the time limit has passed or the query
// is cancelled. It carries the engine's user agent and nothing else about the user; redirections
// are followed only to the same host and scheme. While an answer arrives it reports the bytes
// received and, when the answer announces its length, the total (post_reporting); an answer that
// stops coming within the time limit is a time-out, not a short answer. The limits a request
// sets (HttpRequest: the connection, the silence before and within the answer, the whole
// request) take the place of the transport's own, so that a service of the chain that hangs
// costs seconds. Parts of files (get_part, for the files of Gaia DR3 for bulk download) are a GET
// with a Range header and Accept-Encoding identity; an answer longer than the part is stopped,
// and the length of the whole file comes from the header Content-Range.

#pragma once

#include <starbench/star_catalogue.h>

#include <chrono>
#include <memory>

namespace starbench::app {

/// The longest a request may take, including a slow answer of the archive to a dense region.
inline constexpr std::chrono::seconds catalogue_request_time_limit{300};

/// A transport made with Qt Network; time_limit is the longest a request may take.
[[nodiscard]] std::shared_ptr<HttpTransport>
catalogue_transport(std::chrono::milliseconds time_limit = catalogue_request_time_limit);

} // namespace starbench::app

// SPDX-License-Identifier: GPL-3.0-or-later

// Right: docs/architecture.md, "Reading files"; docs/architecture.md (sections "Reading
// files" and "Blur"); docs/architecture.md ("Reading files", Limits); docs/architecture.md#blur;
// (docs/architecture.md, limits); "Limits" in docs/architecture.md; the Blur section of
// docs/architecture.md; docs/architecture.md says more; docs/page.md, "The second part"; docs/page.md#the-second-part;
// data.md, "Not checked"; docs/page.md (section "`code` in a heading").
// Wrong, each once: docs/architecture.md, section "Elsewhere";
// docs/architecture.md (section "Reading files", "Second");
// docs/architecture.md ("Reading files", Third);
// docs/architecture.md, under "Not in the table";
// docs/architecture.md (Fifth);
// "Sixth" in docs/architecture.md;
// the Seventh section of docs/architecture.md;
// docs/architecture.md#eighth;
const char* help = "see docs/architecture.md, \"Ninth\"";
// Allowed: docs/architecture.md, "Tenth".
// Wrong, on another page: docs/page.md, section "Gone"; docs/page.md#gone-too; the Third part
// section of page.md; and in a text:
const char* other = "see docs/page.md (\"The second part\", \"Gone as well\")";
// Allowed: docs/page.md, "Left".

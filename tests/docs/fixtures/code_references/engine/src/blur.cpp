// SPDX-License-Identifier: GPL-3.0-or-later
void Blur::run() { blur_row(); }
// Only a comment names in_comment, a "quote and it's end.
/* in_block,
   over two lines */
const char* text = "in_string \" // in_string";
const char* raw = R"x(in_raw " )x";
const int size = 1'000'000; const char quote = '"'; void after_literals();

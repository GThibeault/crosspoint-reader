#include "HtmlArticle.h"

#include <Epub/htmlEntities.h>

#include <algorithm>
#include <charconv>
#include <cstring>

namespace {
constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
constexpr bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
constexpr bool whitespace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

// Inspect only the bounded tag prefix. A data-mw attribute alone can be
// several KB and can contain quoted template source.
bool omit(std::string_view name, std::string_view attributes) {
  if (name == "nav" || name == "aside" || name == "figure" || name == "noscript" || name == "svg" ||
      name == "template" || name == "audio" || name == "video" || name == "iframe")
    return true;
  if (name != "div" && name != "span" && name != "table" && name != "sup" && name != "ol" && name != "ul") {
    return false;
  }
  static constexpr std::string_view HIDDEN[] = {"shortdescription", "mw-editsection", "mw-cite-backlink", "mw-ref",
                                                "reference",        "reflist",        "navbox",           "infobox",
                                                "sidebar",          "noprint",        "metadata",         "hatnote",
                                                "display:none",     "display: none"};
  const auto attrs = attributes.substr(0, attributes.find("data-mw="));
  for (const auto marker : HIDDEN) {
    if (attrs.find(marker) != std::string_view::npos) return true;
  }
  return false;
}

constexpr std::string_view OPEN[] = {"<p>", "<h2>", "<li>"};
constexpr std::string_view CLOSE[] = {"</p>", "</h2>", "</li>"};
}  // namespace

void HtmlArticle::flush() {
  if (used && !failed) {
    failed = !write(context, output, used);
    written += used;
    used = 0;
  }
}

void HtmlArticle::append(std::string_view value) {
  while (!value.empty() && !failed) {
    const auto n = std::min(value.size(), sizeof(output) - used);
    memcpy(output + used, value.data(), n);
    used += n;
    value.remove_prefix(n);
    if (used == sizeof(output)) flush();
  }
}

void HtmlArticle::setStyle(uint8_t next) {
  if (style == next) return;
  if (style & 2) append("</i>");
  if (style & 1) append("</b>");
  if (next & 1) append("<b>");
  if (next & 2) append("<i>");
  style = next;
}

void HtmlArticle::endBlock() {
  setStyle(0);
  if (open) append(CLOSE[static_cast<unsigned>(block)]);
  open = space = false;
  block = Block::Paragraph;
}

void HtmlArticle::text(std::string_view value) {
  // Bound the EPUB line breaker's per-paragraph work, also for giant
  // unspaced runs. Never split the bytes of a UTF-8 codepoint.
  const uint8_t nextStyle = (bold ? 1 : 0) | (italic ? 2 : 0);
  if (space || style != nextStyle) ++wordBreaks;
  if (open && (wordBreaks >= 192 || (size() - blockStart >= 1536 && (space || size() - blockStart >= 2048))) &&
      (static_cast<uint8_t>(value.front()) & 0xc0) != 0x80) {
    endBlock();
  }
  if (!open) {
    append(OPEN[static_cast<unsigned>(block)]);
    blockStart = size();
    wordBreaks = 0;
    open = hasText = true;
  } else if (space) {
    if (style != nextStyle) setStyle(0);
    append(" ");
  }
  space = false;
  setStyle(nextStyle);
  if (value == "&")
    append("&amp;");
  else if (value == "<")
    append("&lt;");
  else if (value == ">")
    append("&gt;");
  else
    append(value);
}

void HtmlArticle::entity(bool complete) {
  const std::string_view ref(token, length);
  if (complete) {
    if (const char* decoded = lookupHtmlEntity(token, length)) {
      text(decoded);
      return;
    }
    if (ref.starts_with("&#")) {
      const bool hex = lower(ref[2]) == 'x';
      const char* end = token + length - 1;
      uint32_t cp = 0;
      const auto result = std::from_chars(token + (hex ? 3 : 2), end, cp, hex ? 16 : 10);
      if (result.ec == std::errc{} && result.ptr == end &&
          ((cp >= 32 && cp <= 0xd7ff) || (cp >= 0xe000 && cp <= 0xfffd) || (cp >= 0x10000 && cp <= 0x10ffff))) {
        if (hex) token[2] = 'x';
        text(ref);
        return;
      }
    }
  }
  text("&");
  append(ref.substr(1));
}

void HtmlArticle::tag() {
  std::string_view input(token, length);
  const bool closing = input.starts_with('/');
  if (closing) input.remove_prefix(1);
  const auto name = input.substr(0, input.find_first_of(" \t\r\n\f/"));
  const bool empty = last == '/';
  if (!closing && !empty && (name == "style" || name == "script")) {
    state = State::Raw;
    rawEnd = name == "style" ? "</style" : "</script";
    length = 0;
    return;
  }
  if (skipDepth) {
    if (name == skipped) {
      if (closing)
        --skipDepth;
      else if (!empty)
        ++skipDepth;
    }
    return;
  }
  if (name == "body") {
    if (closing && body) {
      endBlock();
      append("</body></html>");
      ended = true;
    } else if (!closing && !body) {
      append("<html><body>");
      body = true;
    }
    return;
  }
  if (!body) return;
  if (!closing && !empty && name.size() < sizeof(skipped) && omit(name, input.substr(name.size()))) {
    memcpy(skipped, name.data(), name.size());
    skipped[name.size()] = '\0';
    skipDepth = 1;
    return;
  }
  if (name == "b" || name == "strong" || name == "i" || name == "em") {
    unsigned& level = (name == "b" || name == "strong") ? bold : italic;
    if (closing && level)
      --level;
    else if (!closing && !empty)
      ++level;
    return;
  }
  const bool heading = name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
  if (heading || name == "li" || name == "p" || name == "br" || name == "div" || name == "hr" || name == "blockquote" ||
      name == "section" || name == "dt" || name == "dd" || name == "tr" || name == "pre") {
    // A list item often wraps its first text in a paragraph.
    if (!closing && !open && block == Block::Item && (name == "p" || name == "div")) return;
    endBlock();
    if (!closing && !empty) {
      if (heading) block = Block::Heading;
      if (name == "li") block = Block::Item;
    }
  } else if (name == "td" || name == "th") {
    space = open;
  }
}

void HtmlArticle::consume(char c) {
  if (state == State::Raw) {
    if (length == rawEnd.size()) {
      if (c == '>') state = State::Text;
    } else if (lower(c) == rawEnd[length]) {
      ++length;
    } else {
      length = c == '<' ? 1 : 0;
    }
    return;
  }
  if (state == State::Comment) {
    if (dashes >= 2 && c == '>') state = State::Text;
    dashes = c == '-' ? dashes + 1 : 0;
    return;
  }
  if (state == State::Tag) {
    if (length == 0 && !letter(c) && c != '/' && c != '!' && c != '?') {
      state = State::Text;
      if (body && !skipDepth) text("<");
    } else {
      if (quote) {
        if (c == quote) quote = 0;
      } else if (c == '\'' || c == '"') {
        quote = c;
      } else if (c == '>') {
        state = State::Text;
        tag();
        return;
      }
      if (length < sizeof(token)) token[length++] = lower(c);
      if (length == 3 && memcmp(token, "!--", 3) == 0) {
        dashes = 0;
        state = State::Comment;
      }
      last = c;
      return;
    }
  }
  if (state == State::Entity) {
    if (c == ';') {
      token[length++] = c;
      entity(true);
      state = State::Text;
      return;
    }
    if (length < 24 && (letter(c) || (c >= '0' && c <= '9') || c == '#')) {
      token[length++] = c;
      return;
    }
    entity(false);
    state = State::Text;
  }
  if (c == '<') {
    state = State::Tag;
    length = 0;
    last = 0;
  } else if (body && !skipDepth) {
    if (c == '&') {
      state = State::Entity;
      token[0] = c;
      length = 1;
    } else if (whitespace(c)) {
      space = open;
    } else if (static_cast<uint8_t>(c) >= 32) {
      text({&c, 1});
    }
  }
}

bool HtmlArticle::feed(const uint8_t* bytes, size_t count) {
  for (size_t i = 0; i < count && !failed && !ended; ++i) consume(static_cast<char>(bytes[i]));
  return !failed;
}

bool HtmlArticle::finish() {
  if (!ended || !hasText) return false;
  flush();
  return !failed;
}

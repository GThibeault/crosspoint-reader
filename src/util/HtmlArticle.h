#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// Stream the readable body of an HTML document to the EPUB layout engine's
// XHTML subset. Only generated tags reach the output. Attributes, scripts,
// source nesting and arbitrarily long tokens never grow the working set.
class HtmlArticle {
 public:
  using Writer = bool (*)(void*, const char*, size_t);
  HtmlArticle(Writer write, void* context) : write(write), context(context) {}

  bool feed(const uint8_t* bytes, size_t count);
  bool finish();
  size_t size() const { return written + used; }
  bool writeFailed() const { return failed; }

 private:
  enum class State { Text, Tag, Comment, Entity, Raw };
  enum class Block { Paragraph, Heading, Item };

  void consume(char c);
  void tag();
  void entity(bool complete);
  void text(std::string_view value);
  void endBlock();
  void setStyle(uint8_t style);
  void append(std::string_view value);
  void flush();

  Writer write;
  void* context;
  char output[512];
  size_t used = 0;
  size_t written = 0;
  bool failed = false;

  State state = State::Text;
  std::string_view rawEnd;
  char token[256];
  size_t length = 0;
  char quote = 0;
  char last = 0;
  unsigned dashes = 0;
  bool body = false;
  bool ended = false;
  bool hasText = false;
  char skipped[16] = {};
  unsigned skipDepth = 0;

  Block block = Block::Paragraph;
  bool open = false;
  bool space = false;
  unsigned bold = 0;
  unsigned italic = 0;
  uint8_t style = 0;
  size_t blockStart = 0;
  unsigned wordBreaks = 0;
};

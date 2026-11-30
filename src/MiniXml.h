// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// MiniXml - a small XML parser that remembers byte offsets.
//
// Used to cut specific elements out of session.xml / config.xml while leaving every other
// byte untouched. It does not re-serialize a DOM; it reports the [begin, end) range each
// element occupies in the original text, so entities such as &#xD55C; and indentation in
// the untouched parts are preserved byte for byte.
//
// Supported: XML declaration, PIs, comments, CDATA, elements, attributes (single/double
// quotes), character and entity references. Not supported (parse fails): DOCTYPE/DTD.
// On failure callers must leave the file alone.
#pragma once

#include <string>
#include <vector>

namespace nrr {

struct XmlAttr
{
    std::string name;
    std::wstring value;   // decoded value
    size_t rawBegin = 0;  // offset of the first byte inside the quotes
    size_t rawEnd = 0;    // offset of the closing quote
};

struct XmlElem
{
    std::string name;
    std::vector<XmlAttr> attrs;
    size_t begin = 0;        // offset of '<'
    size_t startTagEnd = 0;  // offset just past the start tag's '>'
    size_t endTagBegin = 0;  // offset of "</" (0 when selfClosing)
    size_t end = 0;          // offset just past the element's last '>'
    bool selfClosing = false;
    int parent = -1;
    std::vector<int> children;

    const XmlAttr* attr(const char* attrName) const;
};

class XmlDoc
{
public:
    // text is UTF-8 (BOM allowed). Returns true on success; err explains a failure.
    bool parse(const std::string& text, std::string& err);

    const std::vector<XmlElem>& elems() const { return elems_; }
    const XmlElem& at(int i) const { return elems_[static_cast<size_t>(i)]; }
    int root() const { return root_; }

    // First child of parent named name, or -1.
    int firstChild(int parent, const char* name) const;
    // All children of parent named name, in document order.
    std::vector<int> childrenNamed(int parent, const char* name) const;

private:
    std::vector<XmlElem> elems_;
    int root_ = -1;
};

// A byte-range edit on the original text.
struct TextEdit
{
    size_t begin;
    size_t end;
    std::string replacement;
};

// Returns false if edits overlap; otherwise writes the result to out.
bool ApplyEdits(const std::string& text, std::vector<TextEdit> edits, std::string& out);

// Range that removes an element together with its line: if only whitespace precedes the
// element on its line, the preceding line break is removed too.
TextEdit RemoveElementEdit(const std::string& text, const XmlElem& e);

enum class EscapeStyle
{
    // Notepad++ <= 8.9.2 config.xml (TinyXml): every UTF-16 unit outside 0x20..0x7E as
    // &#xHHHH; (surrogate halves separately - TinyXml only decodes up to 4 hex digits).
    TinyXml,
    // Notepad++ >= 8.9.3 (pugixml): same, but a surrogate pair becomes one &#x1F600;.
    Standard,
};

// Escapes an attribute value the way Notepad++ reads it back. Result is pure ASCII:
// & < > " ' become entities, other characters outside 0x20..0x7E become &#x...;.
std::string NppAttrEscape(const std::wstring& s, EscapeStyle style = EscapeStyle::TinyXml);

} // namespace nrr

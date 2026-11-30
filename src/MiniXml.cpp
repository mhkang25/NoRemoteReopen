// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MiniXml.h"

#include <algorithm>
#include <cstring>

namespace nrr {

const XmlAttr* XmlElem::attr(const char* attrName) const
{
    for (const XmlAttr& a : attrs)
    {
        if (a.name == attrName)
            return &a;
    }
    return nullptr;
}

namespace {

constexpr int kMaxDepth = 256;

bool IsWs(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool IsNameStart(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == ':' || c >= 0x80;
}

bool IsNameChar(unsigned char c)
{
    return IsNameStart(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

void AppendCodePoint(std::wstring& out, unsigned long cp)
{
    if (cp > 0xFFFF)
    {
        cp -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
    }
    else
    {
        out.push_back(static_cast<wchar_t>(cp));
    }
}

class Parser
{
public:
    Parser(const std::string& s, std::vector<XmlElem>& out, std::string& err)
        : s_(s), out_(out), err_(err)
    {
    }

    bool document(int& root)
    {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF &&
            static_cast<unsigned char>(s_[1]) == 0xBB && static_cast<unsigned char>(s_[2]) == 0xBF)
            p_ = 3;

        // prolog
        for (;;)
        {
            skipWs();
            if (starts("<?") || starts("<!--"))
            {
                if (!misc())
                    return false;
                continue;
            }
            if (starts("<!"))
                return fail("DOCTYPE/DTD is not supported");
            break;
        }
        if (p_ >= s_.size() || s_[p_] != '<')
            return fail("no root element");
        root = -1;
        if (!element(-1, 0, root))
            return false;
        // epilog
        for (;;)
        {
            skipWs();
            if (p_ >= s_.size())
                return true;
            if (starts("<?") || starts("<!--"))
            {
                if (!misc())
                    return false;
                continue;
            }
            return fail("content after the root element");
        }
    }

    // Decodes [b, e) (UTF-8 + references) into out. False on a bad reference or bad UTF-8.
    bool decode(size_t b, size_t e, std::wstring& out)
    {
        out.clear();
        size_t i = b;
        while (i < e)
        {
            unsigned char c = static_cast<unsigned char>(s_[i]);
            if (c == '&')
            {
                size_t semi = s_.find(';', i + 1);
                if (semi == std::string::npos || semi >= e || semi - i > 12)
                    return failAt(i, "bad entity");
                std::string ref = s_.substr(i + 1, semi - i - 1);
                if (ref == "lt") out.push_back(L'<');
                else if (ref == "gt") out.push_back(L'>');
                else if (ref == "amp") out.push_back(L'&');
                else if (ref == "quot") out.push_back(L'"');
                else if (ref == "apos") out.push_back(L'\'');
                else if (ref.size() >= 2 && ref[0] == '#')
                {
                    bool hex = (ref[1] == 'x');
                    size_t start = hex ? 2 : 1;
                    if (start >= ref.size())
                        return failAt(i, "empty character reference");
                    unsigned long cp = 0;
                    for (size_t k = start; k < ref.size(); ++k)
                    {
                        char d = ref[k];
                        int v;
                        if (d >= '0' && d <= '9') v = d - '0';
                        else if (hex && d >= 'a' && d <= 'f') v = d - 'a' + 10;
                        else if (hex && d >= 'A' && d <= 'F') v = d - 'A' + 10;
                        else return failAt(i, "bad character reference");
                        cp = cp * (hex ? 16 : 10) + static_cast<unsigned long>(v);
                        if (cp > 0x10FFFF)
                            return failAt(i, "character reference out of range");
                    }
                    if (cp == 0)
                        return failAt(i, "NUL character reference");
                    // Notepad++ (TinyXml) writes surrogate halves separately (&#xD83D;&#xDE00;) - accept them.
                    AppendCodePoint(out, cp);
                }
                else
                    return failAt(i, "unknown entity");
                i = semi + 1;
                continue;
            }
            if (c < 0x80)
            {
                if (c < 0x20 && c != '\t' && c != '\r' && c != '\n')
                    return failAt(i, "control character");
                out.push_back(static_cast<wchar_t>(c));
                ++i;
                continue;
            }
            // UTF-8 multi-byte sequence
            int len;
            unsigned long cp;
            if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
            else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
            else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
            else return failAt(i, "bad UTF-8");
            if (i + static_cast<size_t>(len) > e)
                return failAt(i, "truncated UTF-8");
            for (int k = 1; k < len; ++k)
            {
                unsigned char cc = static_cast<unsigned char>(s_[i + static_cast<size_t>(k)]);
                if ((cc & 0xC0) != 0x80)
                    return failAt(i, "bad UTF-8");
                cp = (cp << 6) | (cc & 0x3F);
            }
            static const unsigned long kMin[5] = {0, 0, 0x80, 0x800, 0x10000};
            if (cp < kMin[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                return failAt(i, "bad UTF-8");
            AppendCodePoint(out, cp);
            i += static_cast<size_t>(len);
        }
        return true;
    }

private:
    bool fail(const char* msg) { return failAt(p_, msg); }

    bool failAt(size_t pos, const char* msg)
    {
        if (err_.empty())
            err_ = std::string(msg) + " (offset " + std::to_string(pos) + ")";
        return false;
    }

    bool starts(const char* lit) const
    {
        size_t n = std::strlen(lit);
        return p_ + n <= s_.size() && s_.compare(p_, n, lit) == 0;
    }

    void skipWs()
    {
        while (p_ < s_.size() && IsWs(s_[p_]))
            ++p_;
    }

    bool name(std::string& n)
    {
        if (p_ >= s_.size() || !IsNameStart(static_cast<unsigned char>(s_[p_])))
            return fail("name expected");
        size_t b = p_;
        while (p_ < s_.size() && IsNameChar(static_cast<unsigned char>(s_[p_])))
            ++p_;
        n = s_.substr(b, p_ - b);
        return true;
    }

    bool skipPast(const char* lit, const char* what)
    {
        size_t f = s_.find(lit, p_);
        if (f == std::string::npos)
            return fail(what);
        p_ = f + std::strlen(lit);
        return true;
    }

    // comment or PI
    bool misc()
    {
        if (starts("<!--"))
        {
            p_ += 4;
            size_t f = s_.find("--", p_);
            if (f == std::string::npos)
                return fail("unterminated comment");
            if (f + 2 >= s_.size() || s_[f + 2] != '>')
                return failAt(f, "-- inside comment");
            p_ = f + 3;
            return true;
        }
        // "<?"
        p_ += 2;
        std::string target;
        if (!name(target))
            return false;
        return skipPast("?>", "unterminated PI");
    }

    bool element(int parent, int depth, int& index)
    {
        if (depth > kMaxDepth)
            return fail("nesting too deep");

        XmlElem e;
        e.begin = p_;
        e.parent = parent;
        ++p_; // '<'
        if (!name(e.name))
            return false;

        // attributes
        for (;;)
        {
            size_t before = p_;
            skipWs();
            bool hadWs = p_ > before;
            if (p_ >= s_.size())
                return fail("unterminated start tag");
            if (starts("/>"))
            {
                p_ += 2;
                e.selfClosing = true;
                break;
            }
            if (s_[p_] == '>')
            {
                ++p_;
                break;
            }
            if (!hadWs)
                return fail("missing whitespace before attribute");

            XmlAttr a;
            if (!name(a.name))
                return false;
            skipWs();
            if (p_ >= s_.size() || s_[p_] != '=')
                return fail("'=' expected");
            ++p_;
            skipWs();
            if (p_ >= s_.size() || (s_[p_] != '"' && s_[p_] != '\''))
                return fail("quote expected");
            char q = s_[p_];
            a.rawBegin = p_ + 1;
            size_t close = s_.find(q, a.rawBegin);
            if (close == std::string::npos)
                return fail("unterminated attribute value");
            a.rawEnd = close;
            if (s_.find('<', a.rawBegin) < close)
                return failAt(a.rawBegin, "'<' in attribute value");
            if (!decode(a.rawBegin, a.rawEnd, a.value))
                return false;
            for (const XmlAttr& other : e.attrs)
            {
                if (other.name == a.name)
                    return failAt(a.rawBegin, "duplicate attribute");
            }
            e.attrs.push_back(std::move(a));
            p_ = close + 1;
        }
        e.startTagEnd = p_;

        index = static_cast<int>(out_.size());
        out_.push_back(std::move(e));
        if (parent >= 0)
            out_[static_cast<size_t>(parent)].children.push_back(index);

        if (out_[static_cast<size_t>(index)].selfClosing)
        {
            out_[static_cast<size_t>(index)].end = p_;
            return true;
        }

        // content
        for (;;)
        {
            if (p_ >= s_.size())
                return fail("unterminated element");
            if (starts("</"))
            {
                size_t endTagBegin = p_;
                p_ += 2;
                std::string n;
                if (!name(n))
                    return false;
                if (n != out_[static_cast<size_t>(index)].name)
                    return fail("end tag name mismatch");
                skipWs();
                if (p_ >= s_.size() || s_[p_] != '>')
                    return fail("'>' expected");
                ++p_;
                out_[static_cast<size_t>(index)].endTagBegin = endTagBegin;
                out_[static_cast<size_t>(index)].end = p_;
                return true;
            }
            if (starts("<!--") || starts("<?"))
            {
                if (!misc())
                    return false;
                continue;
            }
            if (starts("<![CDATA["))
            {
                p_ += 9;
                if (!skipPast("]]>", "unterminated CDATA"))
                    return false;
                continue;
            }
            if (starts("<!"))
                return fail("declaration inside element");
            if (s_[p_] == '<')
            {
                int child = -1;
                if (!element(index, depth + 1, child))
                    return false;
                continue;
            }
            // text: only validate references and UTF-8
            size_t b = p_;
            size_t lt = s_.find('<', p_);
            size_t e2 = (lt == std::string::npos) ? s_.size() : lt;
            std::wstring dummy;
            if (!decode(b, e2, dummy))
                return false;
            p_ = e2;
        }
    }

    const std::string& s_;
    std::vector<XmlElem>& out_;
    std::string& err_;
    size_t p_ = 0;
};

} // namespace

bool XmlDoc::parse(const std::string& text, std::string& err)
{
    elems_.clear();
    root_ = -1;
    err.clear();
    Parser parser(text, elems_, err);
    int root = -1;
    if (!parser.document(root))
    {
        elems_.clear();
        if (err.empty())
            err = "XML parse error";
        return false;
    }
    root_ = root;
    return true;
}

int XmlDoc::firstChild(int parent, const char* name) const
{
    if (parent < 0)
        return -1;
    for (int c : at(parent).children)
    {
        if (at(c).name == name)
            return c;
    }
    return -1;
}

std::vector<int> XmlDoc::childrenNamed(int parent, const char* name) const
{
    std::vector<int> r;
    if (parent < 0)
        return r;
    for (int c : at(parent).children)
    {
        if (at(c).name == name)
            r.push_back(c);
    }
    return r;
}

bool ApplyEdits(const std::string& text, std::vector<TextEdit> edits, std::string& out)
{
    std::stable_sort(edits.begin(), edits.end(),
                     [](const TextEdit& a, const TextEdit& b) { return a.begin < b.begin; });
    out.clear();
    out.reserve(text.size());
    size_t pos = 0;
    for (const TextEdit& ed : edits)
    {
        if (ed.begin < pos || ed.end < ed.begin || ed.end > text.size())
            return false;
        out.append(text, pos, ed.begin - pos);
        out.append(ed.replacement);
        pos = ed.end;
    }
    out.append(text, pos, std::string::npos);
    return true;
}

TextEdit RemoveElementEdit(const std::string& text, const XmlElem& e)
{
    size_t b = e.begin;
    size_t bb = b;
    while (bb > 0 && (text[bb - 1] == ' ' || text[bb - 1] == '\t'))
        --bb;
    if (bb > 0 && text[bb - 1] == '\n')
    {
        --bb;
        if (bb > 0 && text[bb - 1] == '\r')
            --bb;
        b = bb;
    }
    return TextEdit{b, e.end, std::string()};
}

namespace {

void AppendHexRef(std::string& out, unsigned long cp)
{
    static const char kHex[] = "0123456789ABCDEF";
    out += "&#x";
    int digits = cp > 0xFFFF ? 5 : 4;
    if (cp > 0xFFFFF)
        digits = 6;
    for (int d = digits - 1; d >= 0; --d)
        out.push_back(kHex[(cp >> (4 * d)) & 0xF]);
    out.push_back(';');
}

} // namespace

std::string NppAttrEscape(const std::wstring& s, EscapeStyle style)
{
    std::string out;
    out.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i)
    {
        unsigned long c = static_cast<unsigned long>(s[i]) & 0xFFFF;
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:
            if (c >= 32 && c <= 126)
            {
                out.push_back(static_cast<char>(c));
            }
            else if (style == EscapeStyle::Standard && c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() &&
                     (static_cast<unsigned long>(s[i + 1]) & 0xFC00) == 0xDC00)
            {
                unsigned long lo = static_cast<unsigned long>(s[i + 1]) & 0xFFFF;
                AppendHexRef(out, 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00));
                ++i;
            }
            else
            {
                AppendHexRef(out, c);
            }
        }
    }
    return out;
}

} // namespace nrr

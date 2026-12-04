#include "pat/loc/message.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <utility>

namespace pat::loc {

namespace {

using namespace std::string_view_literals;

constexpr std::string_view kGroupSeparator = "\xC2\xA0";  // U+00A0 NO-BREAK SPACE

bool is_name_start(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool is_name_char(char c) noexcept {
    return is_name_start(c) || (c >= '0' && c <= '9');
}

const Arg* find_arg(std::span<const Arg> args, std::string_view name) noexcept {
    for (const Arg& arg : args) {
        if (arg.name() == name)
            return &arg;
    }
    return nullptr;
}

constexpr std::array kNameParts{std::pair{"name"sv, NamePart::First},
                                std::pair{"full"sv, NamePart::Full},
                                std::pair{"first"sv, NamePart::First},
                                std::pair{"patronymic"sv, NamePart::Patronymic},
                                std::pair{"surname"sv, NamePart::Surname}};
constexpr std::array kNameCases{
    NameCase::Nom, NameCase::Gen, NameCase::Dat, NameCase::Acc, NameCase::Ins, NameCase::Prep};

bool append_name(Output& out, const Entity& entity, NamePart part, NameCase form, const NameForms* names) {
    std::array<std::string_view, 3> keys{};
    switch (part) {
        case NamePart::First:
            keys[0] = entity.first;
            break;
        case NamePart::Patronymic:
            keys[0] = entity.patronymic;
            break;
        case NamePart::Surname:
            keys[0] = entity.surname;
            break;
        case NamePart::Name:
        case NamePart::Full:
            keys = {entity.name.empty() ? entity.first : entity.name, entity.patronymic, entity.surname};
            break;
    }

    std::array<std::string_view, 3> parts{};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].empty())
            continue;
        const auto text = names == nullptr ? std::nullopt : names->find(keys[i], form);
        if (!text.has_value()) {
            if (form == NameCase::Nom && (part == NamePart::Name || part == NamePart::Full) &&
                !entity.fallback.empty()) {
                out.append(entity.fallback);
                return true;
            }
            return false;
        }
        parts[i] = *text;
    }
    bool first = true;
    for (const std::string_view text : parts) {
        if (text.empty())
            continue;
        if (!first)
            out.append(" ");
        out.append(text);
        first = false;
    }
    if (first && part != NamePart::Name && part != NamePart::Full)
        return false;
    if (first && (part == NamePart::Name || part == NamePart::Full)) {
        if (entity.fallback.empty() || form != NameCase::Nom)
            return false;
        out.append(entity.fallback);
    }
    return true;
}

}  // namespace

// ---- Output ----------------------------------------------------------------------------------

void Output::append(std::string_view piece) {
    if (str_ != nullptr) {
        str_->append(piece);
        written_ += piece.size();
        return;
    }
    if (truncated_ || piece.empty())
        return;
    const std::size_t room = span_.size() - written_;
    std::size_t n = std::min(room, piece.size());
    if (n < piece.size()) {
        // Do not cut a multi-byte sequence: step back while the first dropped byte is a continuation.
        while (n > 0 && (static_cast<unsigned char>(piece[n]) & 0xC0) == 0x80)
            --n;
        truncated_ = true;
    }
    if (n != 0)
        std::copy_n(piece.data(), n, span_.data() + written_);
    written_ += n;
}

// ---- integers --------------------------------------------------------------------------------

std::string_view
format_integer(std::span<char, kIntegerBufferSize> buffer, std::int64_t value, bool group) noexcept {
    // Digits are produced from the end of the buffer towards the front.
    std::size_t pos = buffer.size();
    const bool negative = value < 0;
    std::uint64_t magnitude =
        negative ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
    int digits = 0;
    do {
        if (group && digits > 0 && digits % 3 == 0) {
            pos -= kGroupSeparator.size();
            buffer[pos] = kGroupSeparator[0];
            buffer[pos + 1] = kGroupSeparator[1];
        }
        buffer[--pos] = static_cast<char>('0' + magnitude % 10);
        magnitude /= 10;
        ++digits;
    } while (magnitude != 0);
    if (negative)
        buffer[--pos] = '-';
    return std::string_view(buffer.data() + pos, buffer.size() - pos);
}

// ---- errors ----------------------------------------------------------------------------------

std::string message_error_code_name(MessageErrorCode code) {
    return std::format("LC{:03}", static_cast<unsigned>(code));
}

// ---- compile ---------------------------------------------------------------------------------

namespace {

using Err = core::Result<CompiledMessage, MessageError>;

Err fail(MessageErrorCode code, std::size_t offset, std::string message) {
    return Err::err(MessageError{code, offset, std::move(message)});
}

}  // namespace

core::Result<CompiledMessage, MessageError> CompiledMessage::compile(std::string_view text,
                                                                     const PluralRule& rule) {
    if (text.size() >= std::numeric_limits<std::uint32_t>::max() / 2)
        return fail(MessageErrorCode::TooLong, 0, "message is too long");

    CompiledMessage out;
    out.rule_ = rule;
    std::string literal;  // the literal run being accumulated, with escapes resolved

    const auto flush_literal = [&out, &literal]() {
        if (literal.empty())
            return;
        Segment seg;
        seg.kind = Segment::Kind::Literal;
        seg.text_begin = static_cast<std::uint32_t>(out.pool_.size());
        seg.text_len = static_cast<std::uint32_t>(literal.size());
        out.pool_ += literal;
        out.segments_.push_back(seg);
        literal.clear();
    };

    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (c == '}') {
            if (i + 1 < n && text[i + 1] == '}') {
                literal += '}';
                i += 2;
                continue;
            }
            return fail(
                MessageErrorCode::UnmatchedClose, i, "unmatched '}' (write '}}' for a literal brace)");
        }
        if (c != '{') {
            literal += c;
            ++i;
            continue;
        }
        if (i + 1 < n && text[i + 1] == '{') {
            literal += '{';
            i += 2;
            continue;
        }

        // A field: `{name}`, `{name:group}` or `{name:plural(a|b|c)}`.
        const std::size_t open = i;
        std::size_t p = i + 1;
        if (p >= n)
            return fail(MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");
        if (!is_name_start(text[p])) {
            if (text[p] == '}')
                return fail(MessageErrorCode::BadName,
                            p,
                            "empty parameter name (write '{{' for a literal brace; positional "
                            "parameters are not supported)");
            return fail(MessageErrorCode::BadName,
                        p,
                        "a parameter name starts with a letter or '_' (write '{{' for a literal brace)");
        }
        const std::size_t name_begin = p;
        while (p < n && is_name_char(text[p]))
            ++p;
        const std::string_view name = text.substr(name_begin, p - name_begin);
        if (p >= n)
            return fail(MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");

        Segment seg;
        std::string_view selection;
        if (text[p] == '.') {
            const std::size_t begin = ++p;
            while (p < n && is_name_char(text[p]))
                ++p;
            selection = text.substr(begin, p - begin);
            if (p >= n)
                return fail(MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");
            if (!(selection == "sex" && text[p] == '(')) {
                const auto it =
                    std::ranges::find(kNameParts, selection, [](const auto& item) { return item.first; });
                if (it == kNameParts.end())
                    return fail(MessageErrorCode::BadPart, begin, "unknown name part");
                seg.part = it->second;
                seg.kind = Segment::Kind::Name;
            }
        }

        if (text[p] == '}') {
            if (seg.kind != Segment::Kind::Name)
                seg.kind = Segment::Kind::Param;
            ++p;
        } else if (text[p] == ':' || selection == "sex") {
            const bool dot_sex = selection == "sex";
            const std::size_t mod_begin = dot_sex ? p - selection.size() : ++p;
            if (!dot_sex) {
                while (p < n && is_name_char(text[p]))
                    ++p;
            }
            const std::string_view modifier = text.substr(mod_begin, p - mod_begin);
            if (seg.kind == Segment::Kind::Name && modifier != "case")
                return fail(MessageErrorCode::BadPart, mod_begin, "a name part only accepts 'case'");

            if (modifier == "group") {
                if (p >= n)
                    return fail(
                        MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");
                if (text[p] != '}')
                    return fail(MessageErrorCode::BadName, p, "'group' takes no arguments; expected '}'");
                seg.kind = Segment::Kind::Group;
                ++p;
            } else if (modifier == "case") {
                if (p >= n || text[p] != '(')
                    return fail(MessageErrorCode::BadCase, p, "'case' needs a case name: {actor:case(dat)}");
                const std::size_t form_begin = ++p;
                while (p < n && is_name_char(text[p]))
                    ++p;
                const std::string_view form = text.substr(form_begin, p - form_begin);
                const auto it = std::ranges::find(kNameCases, form, name_case_key);
                if (it == kNameCases.end() || p >= n || text[p] != ')')
                    return fail(MessageErrorCode::BadCase,
                                form_begin,
                                "expected nom, gen, dat, acc, ins or prep followed by ')'");
                if (++p >= n)
                    return fail(
                        MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");
                if (text[p] != '}')
                    return fail(MessageErrorCode::BadCase, p, "expected '}' after the case");
                ++p;
                seg.kind = Segment::Kind::Name;
                seg.form = *it;
            } else if (modifier == "plural" || modifier == "sex") {
                const bool sex = modifier == "sex";
                const auto code = sex ? MessageErrorCode::BadSex : MessageErrorCode::BadPlural;
                if (p >= n || text[p] != '(')
                    return fail(code,
                                p,
                                sex ? "'sex' needs its forms: {actor:sex(male|female)}"
                                    : "'plural' needs its forms: {n:plural(one|few|many)}");
                ++p;
                std::vector<std::string_view> forms;
                std::size_t form_begin = p;
                bool closed = false;
                while (p < n) {
                    const char f = text[p];
                    if (f == '{' || f == '}')
                        return fail(code, p, "braces are not allowed inside forms");
                    if (f == '|') {
                        forms.push_back(text.substr(form_begin, p - form_begin));
                        form_begin = p + 1;
                    } else if (f == ')') {
                        forms.push_back(text.substr(form_begin, p - form_begin));
                        closed = true;
                        ++p;
                        break;
                    }
                    ++p;
                }
                if (!closed)
                    return fail(code, open, "unterminated forms: missing ')'");
                if (p >= n)
                    return fail(
                        MessageErrorCode::UnterminatedField, open, "unterminated field: '{' without '}'");
                if (text[p] != '}')
                    return fail(code, p, "expected '}' after the forms");
                if (!sex && forms.size() != rule.form_count)
                    return fail(MessageErrorCode::WrongFormCount,
                                mod_begin,
                                std::format("plural has {} form(s), the language needs {}",
                                            forms.size(),
                                            static_cast<unsigned>(rule.form_count)));
                if (sex) {
                    if (forms.size() != 2 && forms.size() != 3)
                        return fail(code, mod_begin, "'sex' needs two or three forms");
                    constexpr std::array labels{"m:"sv, "f:"sv, "n:"sv};
                    const auto label_of = [&labels](std::string_view branch) -> std::size_t {
                        for (std::size_t index = 0; index < labels.size(); ++index)
                            if (branch.starts_with(labels[index]))
                                return index;
                        return labels.size();
                    };
                    std::array<std::optional<std::string_view>, labels.size()> ordered;
                    if (std::ranges::any_of(forms,
                                            [&](auto branch) { return label_of(branch) != labels.size(); })) {
                        for (const auto branch : forms) {
                            const auto index = label_of(branch);
                            if (index >= forms.size() || ordered[index].has_value())
                                return fail(code,
                                            mod_begin,
                                            "named forms require m:, f:, and optionally n:, once each");
                            ordered[index] = branch.substr(labels[index].size());
                        }
                        for (std::size_t index = 0; index < forms.size(); ++index)
                            forms[index] = *ordered[index];
                    }
                }
                ++p;
                seg.kind = sex ? Segment::Kind::Sex : Segment::Kind::Plural;
                seg.form_count = static_cast<std::uint8_t>(forms.size());
                seg.forms_begin = static_cast<std::uint32_t>(out.forms_.size());
                for (const std::string_view form : forms) {
                    TextRef ref;
                    ref.begin = static_cast<std::uint32_t>(out.pool_.size());
                    ref.len = static_cast<std::uint32_t>(form.size());
                    out.pool_ += form;
                    out.forms_.push_back(ref);
                }
            } else {
                if (modifier.empty())
                    return fail(MessageErrorCode::UnknownModifier,
                                mod_begin,
                                "empty modifier after ':' (known: group, plural, case, sex)");
                return fail(MessageErrorCode::UnknownModifier,
                            mod_begin,
                            std::format("unknown modifier '{}' (known: group, plural, case, sex)", modifier));
            }
        } else {
            return fail(
                MessageErrorCode::BadName,
                p,
                std::format("unexpected character after the parameter name '{}'; expected '}}' or ':'",
                            name));
        }

        flush_literal();
        seg.text_begin = static_cast<std::uint32_t>(out.pool_.size());
        seg.text_len = static_cast<std::uint32_t>(name.size());
        out.pool_ += name;
        out.segments_.push_back(seg);
        i = p;
    }
    flush_literal();
    return Err::ok(std::move(out));
}

// ---- format ----------------------------------------------------------------------------------

void CompiledMessage::format(Output& out,
                             std::span<const Arg> args,
                             FormatResult& status,
                             const NameForms* names) const {
    std::array<char, kIntegerBufferSize> scratch{};
    const auto bad = [&out, &status](std::string_view name) {
        status.bad_argument = true;
        out.append("{!");
        out.append(name);
        out.append("}");
    };

    for (const Segment& seg : segments_) {
        const std::string_view text = view(seg.text_begin, seg.text_len);
        const Arg* arg = seg.kind == Segment::Kind::Literal ? nullptr : find_arg(args, text);
        switch (seg.kind) {
            case Segment::Kind::Literal:
                out.append(text);
                break;
            case Segment::Kind::Param: {
                if (arg == nullptr)
                    bad(text);
                else if (arg->is_text())
                    out.append(arg->text());
                else if (arg->kind() == Arg::Kind::Number)
                    out.append(format_integer(scratch, arg->number(), false));
                else if (!append_name(out, arg->entity(), seg.part, seg.form, names))
                    bad(text);
                break;
            }
            case Segment::Kind::Group: {
                if (arg == nullptr || arg->kind() != Arg::Kind::Number)
                    bad(text);
                else
                    out.append(format_integer(scratch, arg->number(), true));
                break;
            }
            case Segment::Kind::Plural: {
                if (arg == nullptr || arg->kind() != Arg::Kind::Number) {
                    bad(text);
                    break;
                }
                const std::size_t form = plural_form(rule_, arg->number());
                const TextRef& ref =
                    forms_[seg.forms_begin + std::min<std::size_t>(form, seg.form_count - 1u)];
                out.append(view(ref.begin, ref.len));
                break;
            }
            case Segment::Kind::Name:
                if (arg == nullptr || arg->kind() != Arg::Kind::Entity ||
                    !append_name(out, arg->entity(), seg.part, seg.form, names))
                    bad(text);
                break;
            case Segment::Kind::Sex: {
                if (arg == nullptr || arg->kind() != Arg::Kind::Entity) {
                    bad(text);
                    break;
                }
                const auto form = static_cast<std::size_t>(arg->entity().sex);
                if (form >= seg.form_count) {
                    bad(text);
                    break;
                }
                const TextRef& ref = forms_[seg.forms_begin + form];
                out.append(view(ref.begin, ref.len));
                break;
            }
        }
    }
}

std::vector<ParameterUse> CompiledMessage::parameter_uses() const {
    std::vector<ParameterUse> uses;
    for (const Segment& seg : segments_) {
        if (seg.kind == Segment::Kind::Literal)
            continue;
        ParameterKind kind = ParameterKind::Any;
        switch (seg.kind) {
            case Segment::Kind::Group:
            case Segment::Kind::Plural:
                kind = ParameterKind::Number;
                break;
            case Segment::Kind::Name:
                kind = ParameterKind::Name;
                break;
            case Segment::Kind::Sex:
                kind = ParameterKind::Sex;
                break;
            default:
                break;
        }
        uses.push_back({std::string(view(seg.text_begin, seg.text_len)), kind, seg.part, seg.form});
    }
    return uses;
}

std::vector<std::string> CompiledMessage::parameter_names() const {
    std::vector<std::string> names;
    for (const Segment& seg : segments_) {
        if (seg.kind != Segment::Kind::Literal)
            names.emplace_back(view(seg.text_begin, seg.text_len));
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

bool CompiledMessage::is_plain() const noexcept {
    return std::all_of(segments_.begin(), segments_.end(), [](const Segment& seg) {
        return seg.kind == Segment::Kind::Literal;
    });
}

std::optional<std::string_view> CompiledMessage::plain_text() const noexcept {
    return is_plain() ? std::optional<std::string_view>(pool_) : std::nullopt;
}

}  // namespace pat::loc

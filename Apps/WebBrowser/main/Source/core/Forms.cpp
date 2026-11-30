#include "Forms.h"
#include "Url.h"

namespace web {

namespace {

constexpr size_t MAX_URL = 8192;
constexpr size_t MAX_BODY = 64 * 1024;

/** application/x-www-form-urlencoded */
void encode(std::string& out, const String& text) {
    static const char* const digits = "0123456789ABCDEF";
    auto escape = [&out](unsigned char byte) {
        out += '%';
        out += digits[byte >> 4];
        out += digits[byte & 15];
    };
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '*' || c == '-' || c == '.' || c == '_') {
            out += c;
        } else if (c == ' ') {
            out += '+';
        } else if (c == '\n') {
            escape('\r');
            escape('\n');
        } else if (c != '\r') {
            escape(byte);
        }
    }
}

}

SubmitError formRequest(const Document& document, uint16_t form, uint16_t button, FormRequest& request) {
    if (form >= document.getForms().size()) return SubmitError::Action;
    const Form& target = document.getForms()[form];
    if (target.unsupported) return SubmitError::Unsupported;
    if (target.action.empty()) return SubmitError::Action;
    for (const auto& field : document.getFields()) {
        if (field.form == form && field.type == FieldType::Password) return SubmitError::Password;
    }

    const size_t limit = target.post ? MAX_BODY : MAX_URL;
    std::string query;
    const auto& fields = document.getFields();
    for (size_t i = 0; i < fields.size() && query.size() <= limit; i++) {
        const Field& field = fields[i];
        if (field.form != form || field.name.empty()) continue;
        if ((field.type == FieldType::Checkbox || field.type == FieldType::Radio) && !field.checked) continue;
        if (field.type == FieldType::Submit && i != button) continue;
        if (field.type == FieldType::Select && field.selected >= field.values.size()) continue;
        if (!query.empty()) query += '&';
        encode(query, field.name);
        query += '=';
        encode(query, field.type == FieldType::Select ? field.values[field.selected] : field.value);
    }
    const std::string action = toStd(target.action);
    request.post = target.post;
    if (target.post) {
        // The address stays as it is, and the fields go in the body
        request.url = action;
        request.body = query;
    } else {
        // The fields replace the query, and the page still scrolls to the fragment
        const size_t fragment = action.find('#');
        request.url = action.substr(0, action.find_first_of("?#")) + "?" + query +
            (fragment == std::string::npos ? "" : action.substr(fragment));
        request.body.clear();
    }
    return request.url.size() <= MAX_URL && request.body.size() <= limit ? SubmitError::None : SubmitError::Action;
}

uint16_t formButton(const Document& document, uint16_t form) {
    const auto& fields = document.getFields();
    for (size_t i = 0; i < fields.size(); i++) {
        if (fields[i].form == form && fields[i].type == FieldType::Submit) return static_cast<uint16_t>(i);
    }
    return NO_FIELD;
}

}

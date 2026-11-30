#pragma once

#include "Document.h"

#include <string>

namespace web {

enum class SubmitError {
    None,
    /** A file upload (multipart) or a dialog */
    Unsupported,
    /** Without cookies, signing in can't work */
    Password,
    /** No address, or one that the page may not use */
    Action,
};

/** What sending a form asks of the server */
struct FormRequest {
    std::string url;
    bool post = false;
    /** application/x-www-form-urlencoded, for POST */
    std::string body;
};

/**
 * The request that sends a form: with GET the fields are part of the URL, with POST they are the body.
 * @param button the field of the button that was used, or NO_FIELD
 */
SubmitError formRequest(const Document& document, uint16_t form, uint16_t button, FormRequest& request);

/** @return the first button of a form, or NO_FIELD */
uint16_t formButton(const Document& document, uint16_t form);

}

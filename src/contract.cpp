// The C++ content contract - a technology of xmip-core-contract, in C++.
//
// ADR-0042 decision 3: a contract may be authored in any declared language
// over the C ABI. ADR-0012: the header is the boundary, so this file includes
// xmip_module.h under extern "C" and nothing of Xmip's Rust. The table the
// host sees is plain C; behind it a class holds the state, and exceptions
// never cross the boundary - every entry point catches and answers a status.
//
// What it claims: well-formedness is bytes (ADR-0042 decision 1). A C++
// contract with a real standard overrides `judge` and nothing else.

#include "xmip_module.h"

#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

XmipStr str_of(const std::string &text) {
    XmipStr s;
    s.ptr = reinterpret_cast<const uint8_t *>(text.data());
    s.len = text.size();
    return s;
}

struct Contract {
    std::string descriptor;
};

class Module {
public:
    // Judge the whole stream. The identity contract holds everything; return
    // a message to refuse, empty to hold.
    virtual std::string judge(const Contract &, const std::vector<uint8_t> &) { return {}; }
    virtual ~Module() = default;

    XmipStatus validate(const Contract *contract, const XmipReader &in,
                        const XmipDiagnostic **out, size_t *out_len) {
        std::vector<uint8_t> bytes;
        std::vector<uint8_t> chunk(8192);
        for (;;) {
            int64_t got = in.read(in.ctx, chunk.data(), chunk.size());
            if (got < 0) return static_cast<XmipStatus>(got);
            if (got == 0) break;
            bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + got);
        }
        message_ = judge(*contract, bytes);
        *out = nullptr;
        *out_len = 0;
        if (message_.empty()) return XMIP_OK;
        diagnostic_.code = XMIP_E_CONTRACT;
        diagnostic_.message = str_of(message_);
        diagnostic_.location = str_of(empty_);
        diagnostic_.offset = UINT64_MAX;
        *out = &diagnostic_;
        *out_len = 1;
        return XMIP_E_CONTRACT;
    }

    XmipStr last_error() { return str_of(error_); }
    void fail(const char *what) { error_ = what; }

private:
    XmipDiagnostic diagnostic_{};
    std::string message_;
    std::string error_;
    std::string empty_;
};

Module *as_module(void *state) { return static_cast<Module *>(state); }

XmipStatus configure(void *, XmipStr) { return XMIP_OK; }
XmipStatus start(void *) { return XMIP_OK; }
XmipStatus stop(void *) { return XMIP_OK; }

XmipStatus load(void *, XmipStr descriptor, void **out_contract) {
    if (out_contract == nullptr) return XMIP_E_INVALID;
    auto *contract = new (std::nothrow) Contract{
        std::string(reinterpret_cast<const char *>(descriptor.ptr), descriptor.len)};
    if (contract == nullptr) return XMIP_E_CAPACITY;
    *out_contract = contract;
    return XMIP_OK;
}

void release(void *, void *contract) { delete static_cast<Contract *>(contract); }

XmipStatus validate(void *state, void *contract, const XmipReader *in,
                    const XmipDiagnostic **out, size_t *out_len) {
    if (state == nullptr || in == nullptr || in->read == nullptr || out == nullptr ||
        out_len == nullptr) {
        return XMIP_E_INVALID;
    }
    try {
        return as_module(state)->validate(static_cast<const Contract *>(contract), *in, out, out_len);
    } catch (const std::bad_alloc &) {
        as_module(state)->fail("out of memory while reading the stream");
        return XMIP_E_CAPACITY;
    } catch (...) {
        as_module(state)->fail("an exception reached the boundary");
        return XMIP_E_INTERNAL;
    }
}

XmipStatus implies(void *, void *contract, XmipStr key, XmipStr *out) {
    const auto *c = static_cast<const Contract *>(contract);
    if (c == nullptr || out == nullptr) return XMIP_E_INVALID;
    if (key.len == 10 && std::memcmp(key.ptr, "descriptor", 10) == 0 && !c->descriptor.empty()) {
        *out = str_of(c->descriptor);
        return XMIP_OK;
    }
    return XMIP_E_NOT_FOUND;
}

XmipStr last_error(void *state) { return as_module(state)->last_error(); }
void destroy(void *state) { delete as_module(state); }

const XmipContractVtable VTABLE = {{1u, 0u, configure, start, stop}, load, release, validate,
                                   implies};

XmipStr literal(const char *text) {
    XmipStr s;
    s.ptr = reinterpret_cast<const uint8_t *>(text);
    s.len = std::strlen(text);
    return s;
}

}  // namespace

extern "C" XMIP_EXPORT XmipStatus xmip_create_module_v1(const XmipHost *host, XmipModule *out) {
    if (host == nullptr || out == nullptr) return XMIP_E_INVALID;
    if (host->abi_version != XMIP_ABI_VERSION) return XMIP_E_UNSUPPORTED;
    auto *module = new (std::nothrow) Module();
    if (module == nullptr) return XMIP_E_CAPACITY;
    out->descriptor.abi_version = XMIP_ABI_VERSION;
    out->descriptor.provider = literal("core");
    out->descriptor.module = literal("contract");
    out->descriptor.standard = literal("cpp");
    out->descriptor.trait_major = 1u;
    out->descriptor.trait_minor = 0u;
    out->descriptor.module_major = 0u;
    out->descriptor.module_minor = 1u;
    out->descriptor.module_patch = 0u;
    out->state = module;
    out->vtable = &VTABLE;
    out->last_error = last_error;
    out->destroy = destroy;
    return XMIP_OK;
}

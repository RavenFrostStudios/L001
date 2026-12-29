// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "builtins.hpp"
#include "semantic.hpp"

#include <filesystem>
#include <functional>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace l001 {
namespace {

constexpr uint64_t fnv_basis = 14695981039346656037ULL;
constexpr uint64_t fnv_prime = 1099511628211ULL;

uint64_t hash_parts(std::initializer_list<std::string_view> parts) {
    uint64_t hash = fnv_basis;
    for (auto part : parts) {
        uint64_t length = part.size();
        for (int i = 0; i < 8; ++i) {
            hash ^= static_cast<unsigned char>(length & 0xff);
            hash *= fnv_prime;
            length >>= 8;
        }
        for (unsigned char byte : part) { hash ^= byte; hash *= fnv_prime; }
    }
    return hash;
}

bool declaration_kind(CstKind kind) {
    return kind == CstKind::Function || kind == CstKind::ExternFunction ||
           kind == CstKind::Test ||
           kind == CstKind::Record || kind == CstKind::Enum || kind == CstKind::Constant;
}

std::string_view identity_kind(CstKind kind) {
    switch (kind) {
    case CstKind::Function: return "fn";
    case CstKind::ExternFunction: return "extern-fn";
    case CstKind::Test: return "test";
    case CstKind::Record: return "record";
    case CstKind::Enum: return "enum";
    case CstKind::Constant: return "const";
    default: return "unknown";
    }
}

std::string bare_name(std::string_view detail) {
    if (detail.starts_with("export_c ")) detail.remove_prefix(9);
    else if (detail.starts_with("pub ")) detail.remove_prefix(4);
    return std::string(detail);
}

std::string canonical_type(const Cst& syntax, size_t index) {
    const auto& node = syntax.nodes.at(index);
    std::string canonical;
    if (syntax.lexed.tokens[node.token_begin].text == "&") {
        canonical = "&";
        if (syntax.lexed.tokens[node.token_begin + 1].text == "mut") canonical += "mut ";
    }
    canonical += node.detail;
    if (!node.children.empty()) {
        canonical += "<";
        for (size_t i = 0; i < node.children.size(); ++i) {
            if (i) canonical += ",";
            canonical += canonical_type(syntax, node.children[i]);
        }
        canonical += ">";
    }
    return canonical;
}

OwnershipMode type_ownership(const Cst& syntax, const CstNode& node) {
    if (syntax.lexed.tokens[node.token_begin].text == "&") {
        return syntax.lexed.tokens[node.token_begin + 1].text == "mut"
                   ? OwnershipMode::MutableBorrow : OwnershipMode::SharedBorrow;
    }
    static constexpr std::string_view copy_types[] = {
        "I8", "I16", "I32", "I64", "U8", "U16", "U32", "U64", "USize",
        "F32", "F64", "Bool", "Unit"
    };
    for (auto name : copy_types) if (node.detail == name) return OwnershipMode::Copy;
    if (node.detail == "Text" || node.detail == "Map" || is_builtin_handle(node.detail)) return OwnershipMode::Owned;
    return OwnershipMode::Unknown;
}

} // namespace

TypeId SemanticModel::intern_type(std::string_view canonical) {
    return {hash_parts({"l001-type-v1", canonical})};
}

uint64_t SemanticModel::fingerprint(const SourceSnapshot& source) {
    return hash_parts({"l001-document-v1", source.bytes()});
}

SemanticModel SemanticModel::build(const SourceSnapshot& source, const Cst& syntax) {
    if (!syntax.errors.empty() || syntax.nodes.empty() || syntax.root >= syntax.nodes.size() ||
        syntax.lexed.tokens.empty() || syntax.lexed.tokens.back().span.start != source.bytes().size())
        throw std::invalid_argument("semantic model requires matching, error-free syntax");
    for (const auto& token : syntax.lexed.tokens) {
        if (token.kind != TokenKind::End &&
            source.bytes().substr(token.span.start, token.span.end - token.span.start) != token.text)
            throw std::invalid_argument("semantic model source differs from syntax tokens");
    }
    for (const auto& trivia : syntax.lexed.trivia) {
        if (source.bytes().substr(trivia.span.start, trivia.span.end - trivia.span.start) != trivia.text)
            throw std::invalid_argument("semantic model source differs from syntax trivia");
    }

    SemanticModel model;
    std::string path = source.path().empty() ? "<memory>"
        : std::filesystem::path(source.path()).lexically_normal().generic_string();
    model.file_ = {hash_parts({"l001-file-v1", path})};
    model.document_hash_ = fingerprint(source);
    for (const auto& node : syntax.nodes) {
        if (node.kind == CstKind::Module) { model.module_name_ = node.detail; break; }
    }
    if (model.module_name_.empty()) throw std::invalid_argument("semantic model requires module declaration");
    model.module_ = {hash_parts({"l001-module-v1", model.module_name_})};
    if (syntax.nodes.size() >= std::numeric_limits<uint32_t>::max())
        throw std::length_error("too many HIR nodes");

    model.nodes_.reserve(syntax.nodes.size());
    for (size_t i = 0; i < syntax.nodes.size(); ++i) {
        const auto& concrete = syntax.nodes[i];
        HirNode node;
        node.id = {static_cast<uint32_t>(i + 1)};
        node.kind = static_cast<HirKind>(concrete.kind);
        node.origin = {model.file_, concrete.span, i, model.document_hash_, std::nullopt, {}};
        node.name = concrete.detail;
        for (size_t child : concrete.children) node.children.push_back({static_cast<uint32_t>(child + 1)});
        if (concrete.kind == CstKind::Type) {
            node.type = intern_type(canonical_type(syntax, i));
            node.ownership = type_ownership(syntax, concrete);
        }
        model.nodes_.push_back(std::move(node));
    }

    std::set<std::string> seen_tests;
    for (size_t i = 0; i < syntax.nodes.size(); ++i) {
        const auto& concrete = syntax.nodes[i];
        if (!declaration_kind(concrete.kind)) continue;
        std::string name = concrete.kind == CstKind::Test ? concrete.detail : bare_name(concrete.detail);
        if (concrete.kind == CstKind::Test) {
            if (!seen_tests.insert(name).second)
                throw Diagnostic(concrete.span, "L001-CHECK-001: duplicate test name '" + name + "'");
        }
        SymbolId symbol{hash_parts({"l001-symbol-v1", model.module_name_, identity_kind(concrete.kind), name})};
        HirDeclaration declaration{symbol, {static_cast<uint32_t>(i + 1)}, model.module_name_ + "." + name, {}};
        auto& hir = model.nodes_[i];
        hir.resolved_symbol = symbol;
        if (concrete.kind == CstKind::Record) {
            HirRecordLayout layout;
            layout.symbol = symbol;
            layout.type = intern_type(name);
            layout.name = name;
            layout.origin = hir.origin;
            hir.type = layout.type;
            for (size_t field_id : concrete.children) {
                const auto& field = syntax.nodes[field_id];
                if (field.kind != CstKind::Field || field.children.size() != 1) continue;
                layout.fields.push_back({field.detail, *model.nodes_[field.children[0]].type,
                                         model.nodes_[field_id].origin});
            }
            model.records_.emplace(name, std::move(layout));
        }
        if (concrete.kind == CstKind::Enum) {
            HirEnumLayout layout;
            layout.symbol = symbol;
            layout.type = intern_type(name);
            layout.name = name;
            layout.origin = hir.origin;
            hir.type = layout.type;
            for (size_t variant_id : concrete.children) {
                const auto& variant = syntax.nodes[variant_id];
                if (variant.kind != CstKind::Variant) continue;
                HirEnumVariant item;
                item.name = variant.detail;
                item.origin = model.nodes_[variant_id].origin;
                for (size_t payload_id : variant.children)
                    item.payload.push_back(*model.nodes_[payload_id].type);
                layout.variants.push_back(std::move(item));
            }
            model.enums_.emplace(name, std::move(layout));
        }
        if (concrete.kind == CstKind::Constant) {
            model.constants_.emplace(name, symbol);
            if (!concrete.children.empty()) hir.type = model.nodes_[concrete.children.front()].type;
        }
        if (concrete.kind == CstKind::Function || concrete.kind == CstKind::ExternFunction ||
            concrete.kind == CstKind::Test) {
            if (concrete.kind == CstKind::Test) {
                hir.type = intern_type("Unit");
                hir.name = name;
            } else {
                if (concrete.kind == CstKind::Function && concrete.detail.starts_with("export_c ")) {
                    hir.name = name;
                    hir.exported_c = true;
                    hir.ffi_trust_boundary = true;
                }
                model.functions_.emplace(name, symbol);
            }
            size_t ordinal = 0;
            for (size_t child : concrete.children) {
                const auto& item = syntax.nodes[child];
                if (item.kind == CstKind::Parameter) {
                    std::string number = std::to_string(ordinal++);
                    std::string owner = std::to_string(symbol.value);
                    SymbolId parameter{hash_parts({"l001-parameter-v1", owner, number, item.detail})};
                    declaration.parameters.push_back(parameter);
                    model.parameters_[symbol].emplace(item.detail, parameter);
                    auto& param_hir = model.nodes_[child];
                    param_hir.resolved_symbol = parameter;
                    if (!item.children.empty()) {
                        const auto& type_hir = model.nodes_[item.children.front()];
                        param_hir.type = type_hir.type;
                        param_hir.ownership = type_hir.ownership;
                    }
                } else if (item.kind == CstKind::Type) {
                    hir.type = model.nodes_[child].type;
                } else if (item.kind == CstKind::Effects) {
                    for (size_t token = item.token_begin; token < item.token_end; ++token) {
                        const auto& word = syntax.lexed.tokens[token];
                        if (word.kind == TokenKind::Identifier) hir.declared_effects.push_back(word.text);
                    }
                } else if (item.kind == CstKind::Block) {
                    size_t local_ordinal = 0;
                    std::function<void(size_t)> register_statement = [&](size_t statement) {
                        const auto& binding = syntax.nodes[statement];
                        if (binding.kind == CstKind::Block || binding.kind == CstKind::IfStatement ||
                            binding.kind == CstKind::While || binding.kind == CstKind::For ||
                            binding.kind == CstKind::Match || binding.kind == CstKind::MatchArm) {
                            if (binding.kind == CstKind::For) {
                                std::string number = std::to_string(local_ordinal++);
                                std::string owner = std::to_string(symbol.value);
                                SymbolId local{hash_parts({"l001-local-v1", owner, number, binding.detail})};
                                model.nodes_[statement].resolved_symbol = local;
                            }
                            for (size_t nested : binding.children) {
                                auto kind = syntax.nodes[nested].kind;
                                if (kind == CstKind::Binding || kind == CstKind::Block ||
                                    kind == CstKind::IfStatement || kind == CstKind::While ||
                                    kind == CstKind::For || kind == CstKind::Match ||
                                    kind == CstKind::MatchArm) register_statement(nested);
                            }
                            return;
                        }
                        if (binding.kind == CstKind::Binding) {
                            std::string local_name = binding.detail;
                            auto separator = local_name.find(' ');
                            if (separator != std::string::npos) local_name.erase(0, separator + 1);
                            std::string number = std::to_string(local_ordinal++);
                            std::string owner = std::to_string(symbol.value);
                            SymbolId local{hash_parts({"l001-local-v1", owner, number, local_name})};
                            model.locals_[symbol].emplace(local_name, local);
                            auto& binding_hir = model.nodes_[statement];
                            binding_hir.resolved_symbol = local;
                            if (!binding.children.empty() && syntax.nodes[binding.children[0]].kind == CstKind::Type)
                                binding_hir.type = model.nodes_[binding.children[0]].type;
                        }
                    };
                    register_statement(child);
                }
            }
        }
        model.declarations_.push_back(std::move(declaration));
    }

    if (auto found = model.enums_.find("NumericError"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "NumericError is a reserved standard type");
    if (auto found = model.records_.find("NumericError"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "NumericError is a reserved standard type");
    HirEnumLayout numeric_error;
    numeric_error.symbol = {hash_parts({"l001-builtin-enum-v1", "NumericError"})};
    numeric_error.type = intern_type("NumericError");
    numeric_error.name = "NumericError";
    numeric_error.origin = model.nodes_.front().origin;
    numeric_error.builtin = true;
    numeric_error.copy = true;
    for (std::string_view name : {"InvalidFormat", "OutOfRange", "NonFinite"})
        numeric_error.variants.push_back({std::string(name), {}, numeric_error.origin});
    model.enums_.emplace("NumericError", std::move(numeric_error));

    if (auto found = model.enums_.find("Utf8Error"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "Utf8Error is a reserved standard type");
    if (auto found = model.records_.find("Utf8Error"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "Utf8Error is a reserved standard type");
    HirEnumLayout utf8_error;
    utf8_error.symbol = {hash_parts({"l001-builtin-enum-v1", "Utf8Error"})};
    utf8_error.type = intern_type("Utf8Error");
    utf8_error.name = "Utf8Error";
    utf8_error.origin = model.nodes_.front().origin;
    utf8_error.builtin = true;
    utf8_error.copy = true;
    utf8_error.variants.push_back({"InvalidEncoding", {}, utf8_error.origin});
    model.enums_.emplace("Utf8Error", std::move(utf8_error));

    if (auto found = model.records_.find("File"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "File is a reserved standard type");
    if (auto found = model.enums_.find("File"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "File is a reserved standard type");

    if (auto found = model.records_.find("IoMock"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "IoMock is a reserved standard type");
    if (auto found = model.enums_.find("IoMock"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "IoMock is a reserved standard type");

    if (auto found = model.records_.find("Tensor"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "Tensor is a reserved standard type");
    if (auto found = model.enums_.find("Tensor"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "Tensor is a reserved standard type");

    if (auto found = model.enums_.find("TensorError"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "TensorError is a reserved standard type");
    if (auto found = model.records_.find("TensorError"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "TensorError is a reserved standard type");
    HirEnumLayout tensor_error;
    tensor_error.symbol = {hash_parts({"l001-builtin-enum-v1", "TensorError"})};
    tensor_error.type = intern_type("TensorError");
    tensor_error.name = "TensorError";
    tensor_error.origin = model.nodes_.front().origin;
    tensor_error.builtin = true;
    tensor_error.copy = true;
    for (std::string_view err_name : {"ShapeMismatch", "DtypeMismatch", "InvalidShape",
                                      "InvalidOperation", "OutOfMemory", "NoGradient",
                                      "DeviceUnavailable", "DeviceMismatch", "DeviceExecutionFailed"})
        tensor_error.variants.push_back({std::string(err_name), {}, tensor_error.origin});
    model.enums_.emplace("TensorError", std::move(tensor_error));

    if (auto found = model.records_.find("Json"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "Json is a reserved standard type");
    if (auto found = model.enums_.find("Json"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "Json is a reserved standard type");

    if (auto found = model.enums_.find("JsonError"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "JsonError is a reserved standard type");
    if (auto found = model.records_.find("JsonError"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "JsonError is a reserved standard type");
    HirEnumLayout json_error;
    json_error.symbol = {hash_parts({"l001-builtin-enum-v1", "JsonError"})};
    json_error.type = intern_type("JsonError");
    json_error.name = "JsonError";
    json_error.origin = model.nodes_.front().origin;
    json_error.builtin = true;
    json_error.copy = true;
    for (std::string_view err_name : {"InvalidSyntax", "UnexpectedEof", "InvalidNumber",
                                      "InvalidEscape", "DepthLimitExceeded", "TrailingTokens",
                                      "OutOfMemory"})
        json_error.variants.push_back({std::string(err_name), {}, json_error.origin});
    model.enums_.emplace("JsonError", std::move(json_error));

    if (auto found = model.enums_.find("JsonKind"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "JsonKind is a reserved standard type");
    if (auto found = model.records_.find("JsonKind"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "JsonKind is a reserved standard type");
    HirEnumLayout json_kind;
    json_kind.symbol = {hash_parts({"l001-builtin-enum-v1", "JsonKind"})};
    json_kind.type = intern_type("JsonKind");
    json_kind.name = "JsonKind";
    json_kind.origin = model.nodes_.front().origin;
    json_kind.builtin = true;
    json_kind.copy = true;
    for (std::string_view k_name : {"Null", "Boolean", "Number", "String", "List", "Object"})
        json_kind.variants.push_back({std::string(k_name), {}, json_kind.origin});
    model.enums_.emplace("JsonKind", std::move(json_kind));

    if (auto found = model.records_.find("IoError"); found != model.records_.end())
        throw Diagnostic(found->second.origin.span, "IoError is a reserved standard type");
    if (auto found = model.enums_.find("IoError"); found != model.enums_.end())
        throw Diagnostic(found->second.origin.span, "IoError is a reserved standard type");
    HirRecordLayout io_error;
    io_error.symbol = {hash_parts({"l001-builtin-record-v1", "IoError"})};
    io_error.type = intern_type("IoError");
    io_error.name = "IoError";
    io_error.origin = model.nodes_.front().origin;
    io_error.copy = true;
    io_error.fields.push_back({"code", intern_type("I64"), io_error.origin});
    model.records_.emplace("IoError", std::move(io_error));

    auto call_name = [&](auto&& self, size_t id) -> std::string {
        const auto& node = syntax.nodes.at(id);
        if (node.kind == CstKind::Name) return node.detail;
        if (node.kind == CstKind::FieldAccess && node.children.size() == 1) {
            auto base = self(self, node.children.front());
            if (!base.empty()) return base + "." + node.detail;
        }
        return {};
    };
    for (const auto& call : syntax.nodes) {
        if (call.kind != CstKind::Call || call.children.empty()) continue;
        std::string name = call_name(call_name, call.children.front());
        if (name.starts_with("std.fs.") || name == "std.env.current_dir") {
            bool fs_bool = name == "std.fs.exists" || name == "std.fs.is_file" ||
                           name == "std.fs.is_dir";
            if (!fs_bool) {
                if (name == "std.fs.list_dir")
                    model.register_array("Text", intern_type("Text"), model.nodes_.front().origin);
                else if (name.starts_with("std.fs."))
                    model.register_array("U8", intern_type("U8"), model.nodes_.front().origin);
                std::string okay =
                    (name == "std.fs.read_bytes" || name == "std.fs.read_chunk") ? "Array<U8>" :
                    name == "std.fs.list_dir" ? "Array<Text>" :
                    (name == "std.fs.read_text" || name == "std.env.current_dir") ? "Text" :
                    (name == "std.fs.open_read" || name == "std.fs.open_write") ? "File" :
                    name == "std.fs.write_chunk" ? "USize" : "Unit";
                std::string result_name = "Result<" + okay + ",IoError>";
                HirEnumLayout layout;
                layout.symbol = {hash_parts({"l001-builtin-sum-v1", result_name})};
                layout.type = intern_type(result_name);
                layout.name = result_name;
                layout.origin = model.nodes_.front().origin;
                layout.builtin = true;
                layout.requires_cleanup = true;
                layout.variants.push_back({"Ok", {intern_type(okay)}, layout.origin});
                layout.variants.push_back({"Err", {intern_type("IoError")}, layout.origin});
                model.enums_.emplace(result_name, std::move(layout));
            }
        }
        if (name == "std.io.mock_set_args")
            model.register_array("Text", intern_type("Text"), model.nodes_.front().origin);
        if (name == "std.process.arg" || name == "std.env.get" ||
            name == "std.path.file_name" || name == "std.path.parent" ||
            name == "std.path.extension" || name == "std.io.mock_get_file") {
            constexpr std::string_view option_name = "Option<Text>";
            HirEnumLayout layout;
            layout.symbol = {hash_parts({"l001-builtin-sum-v1", option_name})};
            layout.type = intern_type(option_name);
            layout.name = option_name;
            layout.origin = model.nodes_.front().origin;
            layout.builtin = true;
            layout.requires_cleanup = true;
            layout.variants.push_back({"Some", {intern_type("Text")}, layout.origin});
            layout.variants.push_back({"None", {}, layout.origin});
            model.enums_.emplace(std::string(option_name), std::move(layout));
        }
        if (name == "std.text.from_utf8" || name == "std.text.slice_utf8") {
            constexpr std::string_view result_name = "Result<Text,Utf8Error>";
            HirEnumLayout layout;
            layout.symbol = {hash_parts({"l001-builtin-sum-v1", result_name})};
            layout.type = intern_type(result_name);
            layout.name = result_name;
            layout.origin = model.nodes_.front().origin;
            layout.builtin = true;
            layout.requires_cleanup = true;
            layout.variants.push_back({"Ok", {intern_type("Text")}, layout.origin});
            layout.variants.push_back({"Err", {intern_type("Utf8Error")}, layout.origin});
            model.enums_.emplace(std::string(result_name), std::move(layout));
        }
        if (name == "std.text.byte_at") {
            constexpr std::string_view option_name = "Option<U8>";
            HirEnumLayout layout;
            layout.symbol = {hash_parts({"l001-builtin-sum-v1", option_name})};
            layout.type = intern_type(option_name);
            layout.name = option_name;
            layout.origin = model.nodes_.front().origin;
            layout.builtin = true;
            layout.copy = true;
            layout.variants.push_back({"Some", {intern_type("U8")}, layout.origin});
            layout.variants.push_back({"None", {}, layout.origin});
            model.enums_.emplace(std::string(option_name), std::move(layout));
        }
        if (name == "std.text.find_byte") {
            constexpr std::string_view option_name = "Option<USize>";
            HirEnumLayout layout;
            layout.symbol = {hash_parts({"l001-builtin-sum-v1", option_name})};
            layout.type = intern_type(option_name);
            layout.name = option_name;
            layout.origin = model.nodes_.front().origin;
            layout.builtin = true;
            layout.copy = true;
            layout.variants.push_back({"Some", {intern_type("USize")}, layout.origin});
            layout.variants.push_back({"None", {}, layout.origin});
            model.enums_.emplace(std::string(option_name), std::move(layout));
        }
        if (name == "std.text.to_bytes") {
            model.register_array("U8", intern_type("U8"), model.nodes_.front().origin);
        }
        if (name == "std.text.split") {
            model.register_array("Text", intern_type("Text"), model.nodes_.front().origin);
        }
        if (name.starts_with("std.tensor.")) {
            std::string op = name.substr(11);
            if (op == "from_f64" || op == "to_f64" || op == "grad_f64")
                model.register_array("F64", intern_type("F64"), model.nodes_.front().origin);
            if (op == "from_f32" || op == "to_f32" || op == "grad_f32")
                model.register_array("F32", intern_type("F32"), model.nodes_.front().origin);
            if (op == "embedding")
                model.register_array("USize", intern_type("USize"), model.nodes_.front().origin);
            std::string okay;
            if (op == "from_f64" || op == "from_f32" || op == "add" || op == "sub" ||
                op == "mul" || op == "matmul" || op == "add_bias" || op == "scale" ||
                op == "tanh" || op == "relu" || op == "sum" || op == "mean" ||
                op == "mse_loss" || op == "softmax_ce_loss" || op == "transpose" ||
                op == "softmax" || op == "gelu" || op == "layer_norm" || op == "embedding" ||
                op == "reshape" || op == "slice_cols" || op == "concat_cols" ||
                op == "to_gpu" || op == "to_cpu")
                okay = "Tensor";
            else if (op == "to_f64" || op == "grad_f64") okay = "Array<F64>";
            else if (op == "to_f32" || op == "grad_f32") okay = "Array<F32>";
            else if (op == "item_f64" || op == "grad_norm" || op == "clip_grad_norm") okay = "F64";
            else if (op == "item_f32") okay = "F32";
            else if (op == "argmax_row") okay = "USize";
            else if (op == "backward" || op == "sgd_step" || op == "adamw_step") okay = "Unit";
            if (!okay.empty()) {
                std::string result_name = "Result<" + okay + ",TensorError>";
                HirEnumLayout layout;
                layout.symbol = {hash_parts({"l001-builtin-sum-v1", result_name})};
                layout.type = intern_type(result_name);
                layout.name = result_name;
                layout.origin = model.nodes_.front().origin;
                layout.builtin = true;
                layout.requires_cleanup = true;
                layout.variants.push_back({"Ok", {intern_type(okay)}, layout.origin});
                layout.variants.push_back({"Err", {intern_type("TensorError")}, layout.origin});
                model.enums_.emplace(result_name, std::move(layout));
            }
        }
        if (name.starts_with("std.json.")) {
            std::string op = name.substr(9);
            auto ensure_option = [&](std::string elem, bool is_copy) {
                std::string opt_name = "Option<" + elem + ">";
                HirEnumLayout layout;
                layout.symbol = {hash_parts({"l001-builtin-sum-v1", opt_name})};
                layout.type = intern_type(opt_name);
                layout.name = opt_name;
                layout.origin = model.nodes_.front().origin;
                layout.builtin = true;
                layout.copy = is_copy;
                layout.requires_cleanup = !is_copy;
                layout.variants.push_back({"Some", {intern_type(elem)}, layout.origin});
                layout.variants.push_back({"None", {}, layout.origin});
                model.enums_.emplace(opt_name, std::move(layout));
            };
            if (op == "parse" || op == "from_f64") {
                std::string result_name = "Result<Json,JsonError>";
                HirEnumLayout layout;
                layout.symbol = {hash_parts({"l001-builtin-sum-v1", result_name})};
                layout.type = intern_type(result_name);
                layout.name = result_name;
                layout.origin = model.nodes_.front().origin;
                layout.builtin = true;
                layout.requires_cleanup = true;
                layout.variants.push_back({"Ok", {intern_type("Json")}, layout.origin});
                layout.variants.push_back({"Err", {intern_type("JsonError")}, layout.origin});
                model.enums_.emplace(result_name, std::move(layout));
            } else if (op == "as_bool") {
                ensure_option("Bool", true);
            } else if (op == "as_i64") {
                ensure_option("I64", true);
            } else if (op == "as_f64") {
                ensure_option("F64", true);
            } else if (op == "as_text") {
                ensure_option("Text", false);
            } else if (op == "get_index" || op == "get_key") {
                ensure_option("Json", false);
            } else if (op == "keys") {
                model.register_array("Text", intern_type("Text"), model.nodes_.front().origin);
            } else if (op == "from_array") {
                model.register_array("Json", intern_type("Json"), model.nodes_.front().origin);
            } else if (op == "to_array") {
                model.register_array("Json", intern_type("Json"), model.nodes_.front().origin);
                ensure_option("Array<Json>", false);
            } else if (op == "from_object") {
                model.register_map("Text", intern_type("Text"), "Json", intern_type("Json"),
                                   model.nodes_.front().origin);
            } else if (op == "to_object") {
                model.register_map("Text", intern_type("Text"), "Json", intern_type("Json"),
                                   model.nodes_.front().origin);
                ensure_option("Json", false);
                ensure_option("Map<Text,Json>", false);
            }
        }
        for (const auto& [suffix, scalar] : {
                 std::pair{"i8", "I8"}, {"i16", "I16"}, {"i32", "I32"},
                 {"i64", "I64"}, {"u8", "U8"}, {"u16", "U16"},
                 {"u32", "U32"}, {"u64", "U64"}, {"usize", "USize"}}) {
            if (name != "std.num.parse_" + std::string(suffix) &&
                name != "std.num.to_" + std::string(suffix)) continue;
            std::string result_name = "Result<" + std::string(scalar) + ",NumericError>";
            HirEnumLayout layout;
            layout.symbol = {hash_parts({"l001-builtin-sum-v1", result_name})};
            layout.type = intern_type(result_name);
            layout.name = result_name;
            layout.origin = model.nodes_.front().origin;
            layout.builtin = true;
            layout.copy = true;
            layout.variants.push_back({"Ok", {intern_type(scalar)}, layout.origin});
            layout.variants.push_back({"Err", {intern_type("NumericError")}, layout.origin});
            model.enums_.emplace(result_name, std::move(layout));
        }
    }

    for (size_t i = 0; i < syntax.nodes.size(); ++i) {
        const auto& concrete = syntax.nodes[i];
        if (concrete.kind != CstKind::Type ||
            (concrete.detail != "Option" && concrete.detail != "Result")) continue;
        std::string name = canonical_type(syntax, i);
        if (name.starts_with("&mut ")) name.erase(0, 5);
        else if (name.starts_with("&")) name.erase(0, 1);
        HirEnumLayout layout;
        layout.symbol = {hash_parts({"l001-builtin-sum-v1", name})};
        layout.type = intern_type(name);
        layout.name = name;
        layout.origin = model.nodes_[i].origin;
        layout.builtin = true;
        layout.requires_cleanup = true;
        if (concrete.detail == "Option" && concrete.children.size() == 1) {
            TypeId payload = intern_type(canonical_type(syntax, concrete.children[0]));
            layout.variants.push_back({"Some", {payload}, layout.origin});
            layout.variants.push_back({"None", {}, layout.origin});
        } else if (concrete.detail == "Result" && concrete.children.size() == 2) {
            TypeId okay = intern_type(canonical_type(syntax, concrete.children[0]));
            TypeId error = intern_type(canonical_type(syntax, concrete.children[1]));
            layout.variants.push_back({"Ok", {okay}, layout.origin});
            layout.variants.push_back({"Err", {error}, layout.origin});
        }
        model.enums_.emplace(name, std::move(layout));
    }

    for (size_t i = 0; i < syntax.nodes.size(); ++i) {
        const auto& concrete = syntax.nodes[i];
        if (concrete.kind == CstKind::Type && concrete.detail == "Array" &&
            concrete.children.size() == 1) {
            size_t element = concrete.children[0];
            model.register_array(canonical_type(syntax, element),
                                 *model.nodes_[element].type, model.nodes_[i].origin);
        }
        if (concrete.kind == CstKind::Type && concrete.detail == "Map" &&
            concrete.children.size() == 2) {
            size_t key = concrete.children[0];
            size_t value = concrete.children[1];
            model.register_map(canonical_type(syntax, key), *model.nodes_[key].type,
                               canonical_type(syntax, value), *model.nodes_[value].type,
                               model.nodes_[i].origin);
        }
    }

    for (auto& node : model.nodes_) {
        if (node.kind != HirKind::Type || node.resolved_symbol) continue;
        if (node.type) {
            if (const auto* layout = model.enum_layout(*node.type); layout && layout->builtin) {
                node.resolved_symbol = layout->symbol;
                continue;
            }
        }
        for (const auto& declaration : model.declarations_) {
            const auto& target = model.node(declaration.node);
            if ((target.kind == HirKind::Record || target.kind == HirKind::Enum) &&
                (node.name == declaration.qualified_name ||
                 model.module_name_ + "." + node.name == declaration.qualified_name)) {
                node.resolved_symbol = declaration.symbol;
                break;
            }
        }
    }
    return model;
}

void SemanticModel::analyze_effects(const Cst& syntax) {
    struct FunctionEffects {
        size_t node;
        bool external;
        std::set<std::string> required;
        std::vector<std::pair<std::string, size_t>> calls;
    };
    std::map<std::string, FunctionEffects> functions;
    auto callee_name = [&](auto&& self, size_t id) -> std::string {
        const auto& node = syntax.nodes.at(id);
        if (node.kind == CstKind::Name) return node.detail;
        if (node.kind == CstKind::FieldAccess && node.children.size() == 1) {
            auto base = self(self, node.children.front());
            if (!base.empty()) return base + "." + node.detail;
        }
        return {};
    };
    for (size_t id : syntax.nodes.at(syntax.root).children) {
        const auto& node = syntax.nodes[id];
        if (node.kind != CstKind::Function && node.kind != CstKind::ExternFunction &&
            node.kind != CstKind::Test) continue;
        auto& hir = nodes_[id];
        std::set<std::string> declared;
        for (size_t child : node.children) {
            const auto& part = syntax.nodes[child];
            if (part.kind != CstKind::Effects) continue;
            for (size_t token = part.token_begin; token < part.token_end; ++token) {
                const auto& word = syntax.lexed.tokens[token];
                if (word.kind != TokenKind::Identifier) continue;
                if (word.text != "io" && word.text != "ffi")
                    throw Diagnostic(word.span, "L001-EFFECT-001: unknown effect '" + word.text + "'");
                if (!declared.insert(word.text).second)
                    throw Diagnostic(word.span, "L001-EFFECT-001: duplicate effect '" + word.text + "'");
            }
        }
        hir.declared_effects.assign(declared.begin(), declared.end());
        bool external = node.kind == CstKind::ExternFunction;
        bool exported_c = node.kind == CstKind::Function && node.detail.starts_with("export_c ");
        hir.ffi_trust_boundary = external || exported_c;
        if (external && !declared.contains("ffi"))
            throw Diagnostic(node.span, "L001-EFFECT-002: extern declaration requires ffi effect");
        std::string key = node.kind == CstKind::Test ? ("$test$" + node.detail) : bare_name(node.detail);
        functions.emplace(std::move(key), FunctionEffects{id, external, declared, {}});
    }
    for (auto& [name, function] : functions) {
        if (function.external) continue;
        auto& summary = nodes_[function.node];
        auto visit = [&](auto&& self, size_t id) -> void {
            const auto& node = syntax.nodes[id];
            auto& hir = nodes_[id];
            if (node.kind == CstKind::Call && !node.children.empty()) {
                std::string callee = callee_name(callee_name, node.children.front());
                if (!callee.empty()) {
                    function.calls.emplace_back(callee, id);
                    if (auto found = functions.find(callee); found != functions.end() && found->second.external)
                        hir.ffi_trust_boundary = true;
                    if (callee.starts_with("std.console.") || callee.starts_with("std.fs.") ||
                        callee.starts_with("std.process.") || callee.starts_with("std.env.") ||
                        callee.starts_with("std.io."))
                        function.required.insert("io");
                    if (callee.starts_with("std.num.format_") ||
                        callee == "std.text.from_utf8" || callee == "std.text.to_bytes" ||
                        callee == "std.text.slice_utf8" || callee == "std.text.trim" ||
                        callee == "std.text.split" ||
                        callee == "std.text.concat" || callee == "std.array.clone" ||
                        callee == "std.array.push" || callee == "std.array.reserve" ||
                        callee == "std.env.get" || callee == "std.env.current_dir" ||
                        callee == "std.path.join" || callee == "std.path.file_name" ||
                        callee == "std.path.parent" || callee == "std.path.extension" ||
                        callee == "std.fs.list_dir" || callee.starts_with("std.io."))
                        summary.local_allocates = true;
                    if (callee == "std.array.push" || callee == "std.array.reserve" ||
                        callee.starts_with("std.io.mock_set_"))
                        summary.local_mutates = true;
                    if (callee == "panic" || callee == "std.assert" || callee == "std.text.from_utf8" ||
                        callee == "std.text.to_bytes" || callee == "std.text.slice_utf8" ||
                        callee.starts_with("std.num.format_") ||
                        (callee.starts_with("std.num.to_") && callee.ends_with("_or_trap")))
                        summary.local_traps = true;
                }
            }
            if (node.kind == CstKind::ArrayExpression) summary.local_allocates = true;
            if (node.kind == CstKind::Assignment) summary.local_mutates = true;
            if (node.kind == CstKind::Index || node.kind == CstKind::Try ||
                node.kind == CstKind::Binary || node.kind == CstKind::Unary)
                summary.local_traps = true;
            for (size_t child : node.children) self(self, child);
        };
        for (size_t child : syntax.nodes[function.node].children)
            if (syntax.nodes[child].kind == CstKind::Block) visit(visit, child);
    }
    bool changed;
    do {
        changed = false;
        for (auto& [name, function] : functions) {
            for (const auto& [callee, id] : function.calls) {
                (void)id;
                auto found = functions.find(callee);
                if (found == functions.end()) continue;
                for (const auto& effect : found->second.required)
                    changed |= function.required.insert(effect).second;
            }
        }
    } while (changed);
    for (const auto& [name, function] : functions) {
        auto& hir = nodes_[function.node];
        hir.inferred_effects.assign(function.required.begin(), function.required.end());
        if (function.external) continue;
        std::set<std::string> declared(hir.declared_effects.begin(), hir.declared_effects.end());
        for (const auto& [callee, id] : function.calls) {
            std::set<std::string> needed;
            if (auto found = functions.find(callee); found != functions.end()) needed = found->second.required;
            if (callee.starts_with("std.console.") || callee.starts_with("std.fs.") ||
                callee.starts_with("std.process.") || callee.starts_with("std.env.") ||
                callee.starts_with("std.io."))
                needed.insert("io");
            for (const auto& effect : needed)
                if (!declared.contains(effect))
                    throw Diagnostic(syntax.nodes[id].span, "L001-EFFECT-002: function '" + name +
                                     "' must declare '" + effect + "' required by '" + callee + "'");
        }
    }
}

const HirNode& SemanticModel::node(NodeId id) const {
    if (id.value == 0 || id.value > nodes_.size()) throw std::out_of_range("invalid HIR NodeId");
    return nodes_[id.value - 1];
}

HirNode* SemanticModel::find_use(Span use, HirKind kind) {
    HirNode* covering = nullptr;
    for (auto& node : nodes_) {
        if (node.kind != kind) continue;
        Span candidate = node.origin.span;
        if (candidate.start == use.start && candidate.end == use.end) return &node;
        if (candidate.start <= use.start && candidate.end >= use.end &&
            (!covering || candidate.end - candidate.start <
                          covering->origin.span.end - covering->origin.span.start)) covering = &node;
    }
    return covering;
}

std::optional<SymbolId> SemanticModel::function_symbol(std::string_view name) const {
    auto found = functions_.find(std::string(name));
    if (found == functions_.end()) return std::nullopt;
    return found->second;
}

std::optional<SymbolId> SemanticModel::constant_symbol(std::string_view name) const {
    auto found = constants_.find(std::string(name));
    if (found == constants_.end()) return std::nullopt;
    return found->second;
}

const HirRecordLayout* SemanticModel::record_layout(std::string_view name) const {
    auto found = records_.find(std::string(name));
    return found == records_.end() ? nullptr : &found->second;
}

const HirRecordLayout* SemanticModel::record_layout(TypeId type) const {
    for (const auto& [name, layout] : records_) {
        (void)name;
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

const HirArrayLayout* SemanticModel::array_layout(std::string_view name) const {
    auto found = arrays_.find(std::string(name));
    return found == arrays_.end() ? nullptr : &found->second;
}

const HirArrayLayout* SemanticModel::array_layout(TypeId type) const {
    for (const auto& [name, layout] : arrays_) {
        (void)name;
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

TypeId SemanticModel::register_array(std::string element_name, TypeId element, SourceOrigin origin) {
    std::string name = "Array<" + element_name + ">";
    TypeId type = intern_type(name);
    auto [found, inserted] = arrays_.emplace(name, HirArrayLayout{type, element, name, origin});
    if (!inserted && found->second.element != element)
        throw std::logic_error("array type identity collision");
    std::string option_name = "Option<" + element_name + ">";
    HirEnumLayout option;
    option.symbol = {hash_parts({"l001-builtin-sum-v1", option_name})};
    option.type = intern_type(option_name);
    option.name = option_name;
    option.origin = origin;
    option.builtin = true;
    option.requires_cleanup = true;
    option.variants.push_back({"Some", {element}, origin});
    option.variants.push_back({"None", {}, origin});
    enums_.emplace(option_name, std::move(option));
    return type;
}

const HirMapLayout* SemanticModel::map_layout(std::string_view name) const {
    auto found = maps_.find(std::string(name));
    return found == maps_.end() ? nullptr : &found->second;
}

const HirMapLayout* SemanticModel::map_layout(TypeId type) const {
    for (const auto& [name, layout] : maps_) {
        (void)name;
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

TypeId SemanticModel::register_map(std::string key_name, TypeId key,
                                   std::string value_name, TypeId value, SourceOrigin origin) {
    std::string name = "Map<" + key_name + "," + value_name + ">";
    TypeId type = intern_type(name);
    auto [found, inserted] = maps_.emplace(name, HirMapLayout{type, key, value, name, origin});
    if (!inserted && (found->second.key != key || found->second.value != value))
        throw std::logic_error("map type identity collision");
    register_array(key_name, key, origin);
    std::string option_name = "Option<" + value_name + ">";
    HirEnumLayout option;
    option.symbol = {hash_parts({"l001-builtin-sum-v1", option_name})};
    option.type = intern_type(option_name);
    option.name = option_name;
    option.origin = origin;
    option.builtin = true;
    option.requires_cleanup = true;
    option.variants.push_back({"Some", {value}, origin});
    option.variants.push_back({"None", {}, origin});
    enums_.emplace(option_name, std::move(option));
    return type;
}

void SemanticModel::mark_record_copy(std::string_view name) {
    auto found = records_.find(std::string(name));
    if (found == records_.end()) throw std::out_of_range("unknown record");
    found->second.copy = true;
    if (auto* node = find_use(found->second.origin.span, HirKind::Record))
        node->ownership = OwnershipMode::Copy;
    for (auto& node : nodes_)
        if (node.type == found->second.type && node.ownership == OwnershipMode::Unknown)
            node.ownership = OwnershipMode::Copy;
}

void SemanticModel::mark_record_owned(std::string_view name) {
    auto found = records_.find(std::string(name));
    if (found == records_.end()) throw std::out_of_range("unknown record");
    found->second.copy = false;
    found->second.requires_cleanup = true;
    if (auto* node = find_use(found->second.origin.span, HirKind::Record))
        node->ownership = OwnershipMode::Owned;
    for (auto& node : nodes_)
        if (node.type == found->second.type && node.ownership == OwnershipMode::Unknown)
            node.ownership = OwnershipMode::Owned;
}

const HirEnumLayout* SemanticModel::enum_layout(std::string_view name) const {
    auto found = enums_.find(std::string(name));
    return found == enums_.end() ? nullptr : &found->second;
}

const HirEnumLayout* SemanticModel::enum_layout(TypeId type) const {
    for (const auto& [name, layout] : enums_) {
        (void)name;
        if (layout.type == type) return &layout;
    }
    return nullptr;
}

void SemanticModel::mark_enum_copy(std::string_view name) {
    auto found = enums_.find(std::string(name));
    if (found == enums_.end()) throw std::out_of_range("unknown enum");
    found->second.copy = true;
    found->second.requires_cleanup = false;
    if (auto* node = find_use(found->second.origin.span, HirKind::Enum))
        node->ownership = OwnershipMode::Copy;
    for (auto& node : nodes_)
        if (node.type == found->second.type && node.ownership == OwnershipMode::Unknown)
            node.ownership = OwnershipMode::Copy;
}

void SemanticModel::mark_enum_owned(std::string_view name) {
    auto found = enums_.find(std::string(name));
    if (found == enums_.end()) throw std::out_of_range("unknown enum");
    found->second.copy = false;
    found->second.requires_cleanup = true;
    if (auto* node = find_use(found->second.origin.span, HirKind::Enum))
        node->ownership = OwnershipMode::Owned;
    for (auto& node : nodes_)
        if (node.type == found->second.type && node.ownership == OwnershipMode::Unknown)
            node.ownership = OwnershipMode::Owned;
}

SymbolId SemanticModel::bind_pattern(Span use, TypeId type, std::string_view name) {
    auto* node = find_use(use, HirKind::Pattern);
    if (!node) throw std::logic_error("pattern binding lacks HIR node");
    std::string position = std::to_string(use.start);
    SymbolId symbol{hash_parts({"l001-pattern-v1", module_name_, position, name})};
    node->resolved_symbol = symbol;
    node->type = type;
    node->ownership = type == intern_type("Text") || array_layout(type) ||
        (record_layout(type) && !record_layout(type)->copy) ||
        (enum_layout(type) && !enum_layout(type)->copy) ? OwnershipMode::Owned : OwnershipMode::Copy;
    return symbol;
}

void SemanticModel::set_constant_value(SymbolId symbol, ScalarConstant value) {
    constant_values_.insert_or_assign(symbol, value);
}

std::optional<ScalarConstant> SemanticModel::constant_value(SymbolId symbol) const {
    auto found = constant_values_.find(symbol);
    if (found == constant_values_.end()) return std::nullopt;
    return found->second;
}

std::optional<SymbolId> SemanticModel::parameter_symbol(SymbolId function, std::string_view name) const {
    auto owner = parameters_.find(function);
    if (owner == parameters_.end()) return std::nullopt;
    auto found = owner->second.find(std::string(name));
    if (found == owner->second.end()) return std::nullopt;
    return found->second;
}

std::optional<SymbolId> SemanticModel::local_symbol(SymbolId function, std::string_view name) const {
    auto owner = locals_.find(function);
    if (owner == locals_.end()) return std::nullopt;
    auto found = owner->second.find(std::string(name));
    if (found == owner->second.end()) return std::nullopt;
    return found->second;
}

std::optional<SymbolId> SemanticModel::binding_symbol(Span use) const {
    for (const auto& node : nodes_)
        if (node.kind == HirKind::Binding && node.origin.span.start == use.start &&
            node.origin.span.end == use.end) return node.resolved_symbol;
    return std::nullopt;
}

std::optional<SymbolId> SemanticModel::loop_symbol(Span use) const {
    for (const auto& node : nodes_)
        if (node.kind == HirKind::For && node.origin.span.start == use.start &&
            node.origin.span.end == use.end) return node.resolved_symbol;
    return std::nullopt;
}

std::optional<SymbolId> SemanticModel::resolve_function(std::string_view name, Span use) {
    auto symbol = function_symbol(name);
    if (symbol) if (auto* call = find_use(use, HirKind::Call)) call->resolved_symbol = symbol;
    return symbol;
}

std::optional<SymbolId> SemanticModel::resolve_parameter(SymbolId function, std::string_view name, Span use) {
    auto symbol = parameter_symbol(function, name);
    if (symbol) if (auto* ref = find_use(use, HirKind::Name)) ref->resolved_symbol = symbol;
    return symbol;
}

std::optional<SymbolId> SemanticModel::resolve_value(SymbolId function, std::string_view name, Span use) {
    auto symbol = local_symbol(function, name);
    if (!symbol) symbol = parameter_symbol(function, name);
    if (symbol) if (auto* ref = find_use(use, HirKind::Name)) ref->resolved_symbol = symbol;
    return symbol;
}

void SemanticModel::resolve_value_symbol(SymbolId symbol, Span use) {
    if (auto* ref = find_use(use, HirKind::Name)) ref->resolved_symbol = symbol;
}

void SemanticModel::annotate_type(Span use, HirKind kind, TypeId type, OwnershipMode mode) {
    if (auto* found = find_use(use, kind)) { found->type = type; found->ownership = mode; }
}

void SemanticModel::annotate_intrinsic(Span use, std::string name, TypeId type) {
    if (auto* found = find_use(use, HirKind::Call)) {
        found->name = std::move(name);
        found->type = type;
        found->ownership = (type == intern_type("Text") || array_layout(type))
            ? OwnershipMode::Owned : OwnershipMode::Copy;
    }
}

void SemanticModel::annotate_text_literal(Span use, std::string decoded) {
    if (auto* found = find_use(use, HirKind::Literal)) found->name = std::move(decoded);
}

void SemanticModel::annotate_pattern(Span use, TypeId type, std::string value) {
    if (auto* found = find_use(use, HirKind::Pattern)) {
        found->type = type;
        found->ownership = OwnershipMode::Copy;
        found->name = std::move(value);
    }
}

std::string SemanticModel::dump() const {
    std::ostringstream out;
    out << "module " << module_name_ << " file=" << file_.value
        << " document=" << document_hash_ << "\n";
    for (const auto& node : nodes_) {
        out << node.id.value << " " << cst_kind_name(static_cast<CstKind>(node.kind))
            << " @" << node.origin.span.start << ":" << node.origin.span.end;
        if (!node.name.empty()) out << " " << node.name;
        if (node.type) out << " type=" << node.type->value;
        if (node.resolved_symbol) out << " symbol=" << node.resolved_symbol->value;
        if (node.kind == HirKind::Function || node.kind == HirKind::ExternFunction) {
            out << " declared_effects={";
            for (size_t i = 0; i < node.declared_effects.size(); ++i) {
                if (i) out << ",";
                out << node.declared_effects[i];
            }
            out << "} inferred_effects={";
            for (size_t i = 0; i < node.inferred_effects.size(); ++i) {
                if (i) out << ",";
                out << node.inferred_effects[i];
            }
            out << "} local_allocates=" << node.local_allocates
                << " local_mutates=" << node.local_mutates
                << " local_traps=" << node.local_traps
                << " ffi_trust_boundary=" << node.ffi_trust_boundary;
        }
        if (node.kind == HirKind::Call && node.ffi_trust_boundary)
            out << " ffi_trust_boundary=1";
        out << "\n";
    }
    return out.str();
}

} // namespace l001

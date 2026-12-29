// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include <array>
#include <sstream>
#include <string>
#include <string_view>

namespace l001 {

template <typename JsonQuoteFn>
inline std::string build_capabilities_json(JsonQuoteFn&& json_string) {
    static constexpr auto implemented = std::to_array<std::string_view>({
        "single_file_module", "immutable_source_snapshots", "utf8_source_validation",
        "trivia_preserving_lexer", "baseline_token_spellings", "scalar_function_interfaces",
        "expected_type_integer_literals", "local_scalar_inference", "bool_unit_literals",
        "checked_integer_arithmetic", "unsigned_bitwise_and_checked_shifts",
        "named_wrapping_integer_intrinsics", "f32_f64_literals_arithmetic_and_comparisons",
        "trapping_checked_numeric_conversions", "initialized_let_var_bindings",
        "local_assignment_and_lexical_blocks", "control_flow_return_and_reachability_checks",
        "if_else_and_same_type_if_expressions", "short_circuit_bool_mir",
        "ordered_call_arguments", "panic_literal_intrinsic", "while_and_half_open_for_ranges",
        "nearest_loop_break_continue", "loop_mir_block_parameter_joins",
        "exhaustive_bool_and_integer_wildcard_match", "match_expressions", "typed_scalar_constant_folding",
        "function_calls", "recursive_function_calls", "named_copy_records",
        "nominal_record_identity", "ordered_record_field_evaluation", "nominal_copy_enums",
        "qualified_variant_construction", "exhaustive_enum_match_with_copy_payload_bindings",
        "tagged_union_enum_c_representation", "copy_option_result_instantiations",
        "expected_type_some_none_ok_err", "owned_sum_cleanup_hooks_reserved",
        "consuming_owned_enum_match", "owned_option_result_payloads",
        "result_question_mark_exact_error_propagation", "option_question_mark_propagation",
        "explicit_result_discard",
        "length_aware_refcounted_utf8_text", "noncopy_record_classification",
        "explicit_whole_value_moves", "branch_loop_move_availability",
        "nonescaping_parameter_and_call_borrows", "conservative_root_overlap_checks",
        "borrowed_record_field_reads_and_mutation", "mir_owned_moves_and_drop_flags",
        "reverse_scope_and_early_exit_cleanup", "owned_replacement_after_rhs",
        "text_and_record_drop_instrumentation", "text_clone_equality_concat_and_byte_len",
        "checked_utf8_runtime_conversion", "copy_element_arrays", "array_owned_elements",
        "map_containers", "std_json", "contextual_array_literals",
        "checked_array_indexing", "array_growth_reserve_clone", "array_bulk_extend", "array_index_assignment",
        "array_copy_pop", "i64_u64_in_place_heapsort", "std_text_checked_utf8_conversion",
        "std_text_byte_extraction_and_utf8_slicing", "std_text_search_trim_and_split",
        "std_console_stdout_stderr_newline", "std_process_argv_option_text", "std_env_and_path",
        "std_fs_byte_text_result_io", "std_fs_dir_and_metadata", "owned_native_file_handles_and_streaming_fs",
        "swappable_io_mock_capabilities",
        "in_repo_cpu_tensor_and_reverse_mode_autodiff", "tensor_backend_vtable_and_simd_blas_dispatch",
        "tensor_transformer_primitives_and_adamw", "tensor_shape_partition_and_multihead_ops",
        "tensor_grad_norm_and_clipping",
        "tensor_gpu_cuda_ptx_backend",
        "hir_source_identity", "verified_mir",
        "target_specific_mir_aggregate_layouts", "qualified_modules_and_imports",
        "module_private_public_visibility", "deterministic_module_discovery",
        "public_interface_hashes", "transitive_external_effect_checks",
        "hir_ffi_trust_boundaries", "restricted_extern_c_scalar_unit_plain_record_calls",
        "extern_c_scoped_scalar_array_views", "export_c_library_emission",
        "m3_integrated_required_std_modules_io_and_c_ffi", "versioned_json_diagnostics",
        "cst_trivia_preserving_formatter", "versioned_checked_symbol_metadata",
        "checked_symbol_callers_layout_inspection", "checked_function_cost_site_inspection",
        "versioned_preview_and_apply_declaration_replacement",
        "project_scoped_incremental_check_and_native_artifact_cache", "hir_mir_c_emit_kinds",
        "local_effect_cost_summaries", "local_manifest_resolution",
        "cross_package_dependency_source_linking",
        "explicit_library_analysis_mode",
        "opt_in_v2_constant_metadata_inspection_and_edits",
        "deterministic_local_lock_data", "native_input_root_validation",
        "deterministic_c17_module_units", "collision_safe_module_symbols",
        "cross_module_c_prototypes", "std_num_decimal_integer_parsing",
        "std_num_result_numeric_conversions", "std_num_numeric_text_formatting",
        "std_num_typed_numeric_error", "std_math_f64_primitives", "manifest_cli_driver", "bounded_argv_subprocesses",
        "build_and_run_metadata", "native_c17_emission", "native_test_blocks_and_incremental_runner", "text_source_diagnostics",
        "capabilities_json", "reserved_future_commands_and_keywords"
    });
    static constexpr auto unsupported = std::to_array<std::string_view>({
        "general_compile_time_evaluation",
        "implicit_numeric_conversions", "array_float_and_stable_sort",
        "ffi_owned_values_borrows_variadics_callbacks", "contracts", "formal_verification",
        "windows_target", "verify_command", "eval_command"
    });
    auto append_list = [&](std::ostringstream& out, const auto& values) {
        out << '[';
        for (size_t i = 0; i < values.size(); ++i) {
            if (i) out << ',';
            out << json_string(values[i]);
        }
        out << ']';
    };
    std::ostringstream out;
    out << "{\"schema_version\":1,\"compiler_version\":\"0.1.0-m1\",\"verification\":{"
        << "\"M1\":\"local_gcc_debug_release_passed\","
        << "\"M2\":\"local_gcc_debug_release_matrix_passed_sanitizer_gate_pending\","
        << "\"M2_sanitizer_gate\":\"pending_separate_verifier\","
        << "\"M3\":\"local_gcc_debug_release_integration_passed_parity_pending\","
        << "\"M4\":\"local_gcc_tooling_gate_passed_external_parity_pending\","
        << "\"M5\":\"local_handoff_external_evidence_snapshot_specific\","
        << "\"layout_model\":\"c17-pointer64-align8-v1_local_gcc_only\","
        << "\"clang_lld_parity\":\"not_verified\","
        << "\"clang_lld_gate\":\"consult_snapshot_evidence\","
        << "\"m2_sanitizer_full_gate\":\"consult_snapshot_evidence\","
        << "\"windows_build_gate\":\"consult_snapshot_evidence\","
        << "\"clean_checkout_ci\":\"consult_snapshot_evidence\","
        << "\"agent_provider_benchmark\":\"consult_snapshot_evidence\","
        << "\"runtime_memory_benchmark\":\"consult_snapshot_evidence\","
        << "\"full_baseline\":\"not_implemented\"},\"implemented\":";
    append_list(out, implemented);
    out << ",\"experimental\":[\"gcc_development_backend\"],\"unsupported\":";
    append_list(out, unsupported);
    out << "}\n";
    return out.str();
}

} // namespace l001

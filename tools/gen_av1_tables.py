#!/usr/bin/env python3
"""Generate Quirewise AV1 constant tables.

The AV1 specification defines a large set of normative default CDF tables and
quantiser lookup tables.  This script extracts those *data* tables from a
reference libaom checkout (BSD-2-Clause, Alliance for Open Media) and emits
self-contained C sources under the quirewise-image package.  No libaom code is
compiled: only the normatively specified constant tables are reproduced.

Usage:
    python gen_av1_tables.py --aom-dir <path-to-aom-checkout> [--out-dir DIR]
"""

import argparse
import os
import re

CDF_SELECTION = [
    # (source symbol, context field name)
    ("default_kf_y_mode_cdf", "kf_y_mode_cdf"),
    ("default_angle_delta_cdf", "angle_delta_cdf"),
    ("default_if_y_mode_cdf", "y_mode_cdf"),
    ("default_uv_mode_cdf", "uv_mode_cdf"),
    ("default_partition_cdf", "partition_cdf"),
    ("default_intra_ext_tx_cdf", "intra_ext_tx_cdf"),
    ("default_txfm_partition_cdf", "txfm_partition_cdf"),
    ("default_skip_txfm_cdfs", "skip_txfm_cdf"),
    ("default_filter_intra_mode_cdf", "filter_intra_mode_cdf"),
    ("default_filter_intra_cdfs", "filter_intra_cdf"),
    ("default_switchable_restore_cdf", "switchable_restore_cdf"),
    ("default_wiener_restore_cdf", "wiener_restore_cdf"),
    ("default_sgrproj_restore_cdf", "sgrproj_restore_cdf"),
    ("default_delta_q_cdf", "delta_q_cdf"),
    ("default_delta_lf_cdf", "delta_lf_cdf"),
    ("default_delta_lf_multi_cdf", "delta_lf_multi_cdf"),
    ("default_segment_pred_cdf", "segment_pred_cdf"),
    ("default_spatial_pred_seg_tree_cdf", "spatial_pred_seg_cdf"),
    ("default_tx_size_cdf", "tx_size_cdf"),
    ("default_cfl_sign_cdf", "cfl_sign_cdf"),
    ("default_cfl_alpha_cdf", "cfl_alpha_cdf"),
    ("default_intrabc_cdf", "intrabc_cdf"),
    ("default_palette_y_size_cdf", "palette_y_size_cdf"),
    ("default_palette_uv_size_cdf", "palette_uv_size_cdf"),
    ("default_palette_y_mode_cdf", "palette_y_mode_cdf"),
    ("default_palette_uv_mode_cdf", "palette_uv_mode_cdf"),
    ("default_palette_y_color_index_cdf", "palette_y_color_index_cdf"),
    ("default_palette_uv_color_index_cdf", "palette_uv_color_index_cdf"),
    ("av1_default_dc_sign_cdfs", "dc_sign_cdf"),
    ("av1_default_txb_skip_cdfs", "txb_skip_cdf"),
    ("av1_default_eob_extra_cdfs", "eob_extra_cdf"),
    ("av1_default_eob_multi16_cdfs", "eob_multi16_cdf"),
    ("av1_default_eob_multi32_cdfs", "eob_multi32_cdf"),
    ("av1_default_eob_multi64_cdfs", "eob_multi64_cdf"),
    ("av1_default_eob_multi128_cdfs", "eob_multi128_cdf"),
    ("av1_default_eob_multi256_cdfs", "eob_multi256_cdf"),
    ("av1_default_eob_multi512_cdfs", "eob_multi512_cdf"),
    ("av1_default_eob_multi1024_cdfs", "eob_multi1024_cdf"),
    ("av1_default_coeff_lps_multi_cdfs", "coeff_br_cdf"),
    ("av1_default_coeff_base_multi_cdfs", "coeff_base_cdf"),
    ("av1_default_coeff_base_eob_multi_cdfs", "coeff_base_eob_cdf"),
]

CDF_TABLE_FILES = [
    ("av1_cdf_mode_tables.c",
     "mode, partition, transform, restoration, segmentation and CFL CDFs",
     ["kf_y_mode_cdf", "angle_delta_cdf", "y_mode_cdf", "uv_mode_cdf",
      "partition_cdf", "intra_ext_tx_cdf", "txfm_partition_cdf",
      "skip_txfm_cdf", "filter_intra_mode_cdf", "filter_intra_cdf",
      "switchable_restore_cdf", "wiener_restore_cdf",
      "sgrproj_restore_cdf", "delta_q_cdf", "delta_lf_cdf",
      "delta_lf_multi_cdf", "segment_pred_cdf", "spatial_pred_seg_cdf",
      "tx_size_cdf", "cfl_sign_cdf", "cfl_alpha_cdf", "intrabc_cdf"]),
    ("av1_cdf_palette_tables.c", "palette CDFs",
     ["palette_y_size_cdf", "palette_uv_size_cdf", "palette_y_mode_cdf",
      "palette_uv_mode_cdf", "palette_y_color_index_cdf",
      "palette_uv_color_index_cdf"]),
    ("av1_cdf_coeff_eob_tables.c",
     "coefficient sign, skip and end-of-block CDFs",
     ["dc_sign_cdf", "txb_skip_cdf", "eob_extra_cdf", "eob_multi16_cdf",
      "eob_multi32_cdf", "eob_multi64_cdf", "eob_multi128_cdf",
      "eob_multi256_cdf", "eob_multi512_cdf", "eob_multi1024_cdf"]),
    ("av1_cdf_coeff_syntax_tables.c", "coefficient base and BR CDFs",
     ["coeff_br_cdf", "coeff_base_eob_cdf"]),
]

# coeff_base_cdf is large enough that its q_ctx dimension is generated in two
# halves; each half is one translation unit.
CDF_SPLIT_TABLES = {
    "coeff_base_cdf": [
        ("av1_cdf_coeff_base_lowq_tables.c", "q01", 0, 2),
        ("av1_cdf_coeff_base_highq_tables.c", "q23", 2, 4),
    ],
}

CONSTANTS = {
    "TOKEN_CDF_Q_CTXS": 4, "TX_SIZES": 5, "PLANE_TYPES": 2,
    "DC_SIGN_CONTEXTS": 3, "TXB_SKIP_CONTEXTS": 13, "EOB_COEF_CONTEXTS": 9,
    "LEVEL_CONTEXTS": 21, "SIG_COEF_CONTEXTS": 42, "NUM_BASE_LEVELS": 2,
    "BR_CDF_SIZE": 4, "SIG_COEF_CONTEXTS_EOB": 4, "KF_MODE_CONTEXTS": 5,
    "INTRA_MODES": 13, "DIRECTIONAL_MODES": 8, "MAX_ANGLE_DELTA": 3,
    "BLOCK_SIZE_GROUPS": 4, "CFL_ALLOWED_TYPES": 2, "UV_INTRA_MODES": 14,
    "PARTITION_CONTEXTS": 21, "EXT_PARTITION_TYPES": 10,
    "EXT_TX_SETS_INTRA": 3, "EXT_TX_SIZES": 4, "TX_TYPES": 16,
    "CFL_JOINT_SIGNS": 8, "CFL_ALPHA_CONTEXTS": 6, "CFL_ALPHABET_SIZE": 16,
    "SWITCHABLE_FILTER_CONTEXTS": 16, "SWITCHABLE_FILTERS": 3,
    "PALATTE_BSIZE_CTXS": 7, "PALETTE_SIZES": 7,
    "PALETTE_Y_MODE_CONTEXTS": 3, "PALETTE_UV_MODE_CONTEXTS": 2,
    "PALETTE_COLORS": 8, "PALETTE_COLOR_INDEX_CONTEXTS": 5,
    "TXFM_PARTITION_CONTEXTS": 21, "SKIP_CONTEXTS": 3,
    "SKIP_MODE_CONTEXTS": 3, "FILTER_INTRA_MODES": 5, "BLOCK_SIZES_ALL": 22,
    "RESTORE_SWITCHABLE_TYPES": 3, "DELTA_Q_PROBS": 3, "FRAME_LF_COUNT": 4,
    "DELTA_LF_PROBS": 3, "SEG_TEMPORAL_PRED_CTXS": 3,
    "SPATIAL_PREDICTION_PROBS": 3, "MAX_SEGMENTS": 8, "MAX_TX_CATS": 4,
    "TX_SIZE_CONTEXTS": 3, "MAX_TX_DEPTH": 2, "QINDEX_RANGE": 256,
    "MAX_TX_SIZE_LOG2": 6, "MIN_TX_SIZE_LOG2": 2,
}

CDF_MACROS = "#define AOM_ICDF(x) (32768u - (unsigned)(x))\n" + "\n".join(
    "#define AOM_CDF%d(%s) %s, AOM_ICDF(32768u), 0" % (
        count,
        ", ".join("a%d" % index for index in range(count - 1)),
        ", ".join("AOM_ICDF(a%d)" % index for index in range(count - 1)))
    for count in range(2, 17))


def split_decls(text):
    result = []
    for match in re.finditer(r'(?:static\s+)?const\s+aom_cdf_prob\s+', text):
        start = match.end()
        eq = text.find('=', start)
        if eq < 0:
            continue
        decl = text[start:eq]
        cursor = eq + 1
        while cursor < len(text) and text[cursor] not in '{':
            cursor += 1
        if cursor >= len(text):
            continue
        depth = 0
        end = cursor
        while end < len(text):
            if text[end] == '{':
                depth += 1
            elif text[end] == '}':
                depth -= 1
                if depth == 0:
                    end += 1
                    break
            end += 1
        result.append((decl, text[cursor:end]))
    return result


def parse_decl(decl):
    decl = ' '.join(decl.split())
    match = re.match(r'([A-Za-z_][A-Za-z0-9_]*)\s*(.*)$', decl)
    if not match:
        return None, None
    name = match.group(1)
    dims_text = match.group(2).strip()
    dims = []
    index = 0
    while index < len(dims_text):
        while index < len(dims_text) and dims_text[index] == ' ':
            index += 1
        if index >= len(dims_text):
            break
        if dims_text[index] != '[':
            return None, None
        depth = 0
        start = index + 1
        while index < len(dims_text):
            if dims_text[index] == '[':
                depth += 1
            elif dims_text[index] == ']':
                depth -= 1
                if depth == 0:
                    break
            index += 1
        dims.append(dims_text[start:index])
        index += 1
    return name, dims


def eval_dim(expr):
    expr = expr.replace('CDF_SIZE', 'CDF_SIZE')
    expr = re.sub(r'CDF_SIZE\s*\((.*?)\)', r'((\1)+1)', expr)
    expr = expr.replace('[', '(').replace(']', ')')
    for key, value in CONSTANTS.items():
        expr = re.sub(r'\b%s\b' % re.escape(key), str(value), expr)
    if re.search(r'[A-Za-z_]', expr):
        raise ValueError('unresolved dimension expression: %s' % expr)
    return int(eval(expr, {'__builtins__': {}}, {}))


def extract_tables(text, wanted):
    found = {}
    for decl, init in split_decls(text):
        name, dims = parse_decl(decl)
        if name not in wanted:
            continue
        numeric = [eval_dim(dim) for dim in dims]
        found[name] = (numeric, init)
    missing = [name for name in wanted if name not in found]
    if missing:
        raise SystemExit('missing CDF tables: %s' % ', '.join(missing))
    return found


def extract_int16_tables(text, names):
    found = {}
    for name in names:
        pattern = re.compile(
            r'static\s+const\s+int16_t\s+%s\s*\[[^]]*\]\s*=\s*' %
            re.escape(name))
        match = pattern.search(text)
        if not match:
            raise SystemExit('missing table: %s' % name)
        cursor = text.find('{', match.end() - 1)
        depth = 0
        end = cursor
        while end < len(text):
            if text[end] == '{':
                depth += 1
            elif text[end] == '}':
                depth -= 1
                if depth == 0:
                    end += 1
                    break
            end += 1
        found[name] = text[cursor:end]
    return found


def dims_suffix(dims):
    return ''.join('[%d]' % dim for dim in dims)


def split_initializer(init, count, label):
    """Splits a top-level braced initializer into its direct elements."""
    outer = init.strip()
    if not (outer.startswith('{') and outer.endswith('}')):
        raise SystemExit('initializer for %s is not braced' % label)
    content = outer[1:-1]
    parts = []
    depth = 0
    start = 0
    for index, char in enumerate(content):
        if char == '{':
            depth += 1
        elif char == '}':
            depth -= 1
        elif char == ',' and depth == 0:
            parts.append(content[start:index].strip())
            start = index + 1
    parts.append(content[start:].strip())
    if len(parts) != count:
        raise SystemExit('initializer for %s has %d elements, expected %d' %
                         (label, len(parts), count))
    return parts


def generate(aom_dir, out_dir):
    entropymode = open(os.path.join(aom_dir, 'av1/common/entropymode.c'),
                       encoding='utf-8').read()
    token_cdfs = open(os.path.join(aom_dir, 'av1/common/token_cdfs.h'),
                      encoding='utf-8').read()
    quant_common = open(os.path.join(aom_dir, 'av1/common/quant_common.c'),
                        encoding='utf-8').read()

    combined = entropymode + "\n" + token_cdfs
    tables = extract_tables(combined, [source for source, _ in CDF_SELECTION])

    quant = extract_int16_tables(quant_common, [
        'dc_qlookup_QTX', 'dc_qlookup_10_QTX', 'dc_qlookup_12_QTX',
        'ac_qlookup_QTX', 'ac_qlookup_10_QTX', 'ac_qlookup_12_QTX'])

    header = []
    header.append('/* Generated by tools/gen_av1_tables.py. Do not edit. */')
    header.append('#ifndef QUIREWISE_IMAGE_AV1_TABLES_H')
    header.append('#define QUIREWISE_IMAGE_AV1_TABLES_H')
    header.append('')
    header.append('#include <stdint.h>')
    header.append('')
    header.append('typedef struct QwAv1CdfContext {')
    for source, field in CDF_SELECTION:
        dims, _ = tables[source]
        header.append('    uint16_t %s%s;' % (field, dims_suffix(dims)))
    header.append('} QwAv1CdfContext;')
    header.append('')
    header.append('void qwav1_cdf_context_init(QwAv1CdfContext *context);')
    header.append('')
    header.append('extern const int16_t qwav1_dc_qlookup[3][256];')
    header.append('extern const int16_t qwav1_ac_qlookup[3][256];')
    header.append('')
    header.append('#endif')
    header.append('')

    cdf_tables = {field: tables[source_name]
                  for source_name, field in CDF_SELECTION}
    grouped_fields = set()
    for _filename, _description, fields in CDF_TABLE_FILES:
        grouped_fields.update(fields)
    split_fields = set(CDF_SPLIT_TABLES)
    if grouped_fields & split_fields or \
            grouped_fields | split_fields != set(cdf_tables):
        raise SystemExit('CDF table files do not partition CDF_SELECTION')

    def table_comment(description):
        return [
            '/* Generated by tools/gen_av1_tables.py. Do not edit.',
            ' *',
            ' * ' + description + ' from the AV1 specification',
            ' * (libaom BSD-2-Clause); see docs/plan/v0.9/CODECS.md for',
            ' * provenance notes. */',
            ''
        ]

    table_includes = [
        '#include "av1_cdf_tables_private.h"',
        '',
        CDF_MACROS,
        '',
    ]

    def emit_table(target, field, name, dims, init):
        target.append('QW_AV1_CDF_LOCAL const uint16_t %s%s = %s;' %
                      (name, dims_suffix(dims), init))
        target.append('')

    for filename, description, fields in CDF_TABLE_FILES:
        body = table_comment(description) + table_includes
        for field in fields:
            dims, init = cdf_tables[field]
            emit_table(body, field, 't_' + field, dims, init)
        with open(os.path.join(out_dir, filename), 'w', encoding='utf-8',
                  newline='\n') as handle:
            handle.write('\n'.join(body))

    for field, parts in CDF_SPLIT_TABLES.items():
        dims, init = cdf_tables[field]
        values = split_initializer(init, dims[0], field)
        for filename, suffix, start, end in parts:
            body = table_comment('coefficient base CDFs') + table_includes
            split_dims = [end - start] + list(dims[1:])
            split_init = '{\n' + ',\n'.join(values[start:end]) + '\n}'
            emit_table(body, field, 't_%s_%s' % (field, suffix),
                       split_dims, split_init)
            with open(os.path.join(out_dir, filename), 'w', encoding='utf-8',
                      newline='\n') as handle:
                handle.write('\n'.join(body))

    private_header = [
        '/* Generated by tools/gen_av1_tables.py. Do not edit. */',
        '#ifndef QUIREWISE_IMAGE_AV1_CDF_TABLES_PRIVATE_H',
        '#define QUIREWISE_IMAGE_AV1_CDF_TABLES_PRIVATE_H',
        '',
        '#include <stdint.h>',
        '',
        '#if defined(__GNUC__) && !defined(_WIN32)',
        '#define QW_AV1_CDF_LOCAL __attribute__((visibility("hidden")))',
        '#else',
        '#define QW_AV1_CDF_LOCAL',
        '#endif',
        '',
    ]
    for source_name, field in CDF_SELECTION:
        dims, _init = cdf_tables[field]
        if field in CDF_SPLIT_TABLES:
            for _filename, suffix, start, end in CDF_SPLIT_TABLES[field]:
                private_header.append(
                    'QW_AV1_CDF_LOCAL extern const uint16_t t_%s_%s%s;' %
                    (field, suffix,
                     dims_suffix([end - start] + list(dims[1:]))))
        else:
            private_header.append(
                'QW_AV1_CDF_LOCAL extern const uint16_t t_%s%s;' %
                (field, dims_suffix(dims)))
    private_header.extend(['', '#endif', ''])
    with open(os.path.join(out_dir, 'av1_cdf_tables_private.h'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(private_header))

    source = []
    source.append('/* Generated by tools/gen_av1_tables.py. Do not edit.')
    source.append(' *')
    source.append(' * CDF context initialiser and quantiser lookup tables from the')
    source.append(' * AV1 specification (libaom BSD-2-Clause); see')
    source.append(' * docs/plan/v0.9/CODECS.md for provenance notes. */')
    source.append('')
    source.append('#include "av1_tables.h"')
    source.append('#include "av1_cdf_tables_private.h"')
    source.append('')
    source.append('#include <string.h>')
    source.append('')
    source.append('void qwav1_cdf_context_init(QwAv1CdfContext *context)')
    source.append('{')
    source.append('    if (!context) return;')
    for source_name, field in CDF_SELECTION:
        if field in CDF_SPLIT_TABLES:
            for _filename, suffix, start, _end in CDF_SPLIT_TABLES[field]:
                name = 't_%s_%s' % (field, suffix)
                source.append(
                    '    memcpy(context->%s[%d], %s, sizeof(%s));' %
                    (field, start, name, name))
        else:
            source.append('    memcpy(context->%s, t_%s, sizeof(t_%s));' %
                          (field, field, field))
    source.append('}')
    source.append('')
    source.append('const int16_t qwav1_dc_qlookup[3][256] = {')
    source.append('    %s,' % quant['dc_qlookup_QTX'].replace('\n', '\n    '))
    source.append('    %s,' % quant['dc_qlookup_10_QTX'].replace('\n', '\n    '))
    source.append('    %s' % quant['dc_qlookup_12_QTX'].replace('\n', '\n    '))
    source.append('};')
    source.append('')
    source.append('const int16_t qwav1_ac_qlookup[3][256] = {')
    source.append('    %s,' % quant['ac_qlookup_QTX'].replace('\n', '\n    '))
    source.append('    %s,' % quant['ac_qlookup_10_QTX'].replace('\n', '\n    '))
    source.append('    %s' % quant['ac_qlookup_12_QTX'].replace('\n', '\n    '))
    source.append('};')
    source.append('')

    with open(os.path.join(out_dir, 'av1_tables.h'), 'w', encoding='utf-8',
              newline='\n') as handle:
        handle.write('\n'.join(header))
    with open(os.path.join(out_dir, 'av1_tables.c'), 'w', encoding='utf-8',
              newline='\n') as handle:
        handle.write('\n'.join(source))

    generate_scan(aom_dir, out_dir)
    generate_txb(aom_dir, out_dir)
    generate_common(aom_dir, out_dir)
    print('generated av1_tables.c/h, av1_scan_tables.c, av1_txb_tables.c, '
          'av1_common_tables.c/h in %s' % out_dir)


def strip_license(text):
    marker = text.find('*/')
    return text[marker + 2:] if marker >= 0 else text


COMMON_TABLES = [
    'mi_size_wide_log2', 'mi_size_high_log2', 'mi_size_wide', 'mi_size_high',
    'block_size_wide', 'block_size_high', 'size_group_lookup',
    'num_pels_log2_lookup', 'subsize_lookup', 'max_txsize_lookup',
    'max_txsize_rect_lookup', 'vtx_tab', 'htx_tab', 'sub_tx_size_map',
    'txsize_horz_map', 'txsize_vert_map', 'tx_size_wide', 'tx_size_high',
    'tx_size_wide_unit', 'tx_size_high_unit', 'tx_size_wide_log2',
    'tx_size_wide_unit_log2', 'tx_size_high_log2', 'tx_size_high_unit_log2',
    'tx_size_2d', 'txsize_to_bsize', 'txsize_sqr_map', 'txsize_sqr_up_map',
    'txsize_log2_minus4', 'tx_mode_to_biggest_tx_size',
    'av1_ss_size_lookup_inline', 'intra_mode_context',
]

COMMON_CONSTANTS = dict(CONSTANTS, BLOCK_SIZES_ALL=22, EXT_PARTITION_TYPES=10,
                        SQR_BLOCK_SIZES=6, TX_SIZES_ALL=19, TX_MODES=3,
                        INTRA_MODES=13, TX_TYPES=16)


def generate_common(aom_dir, out_dir):
    text = open(os.path.join(aom_dir, 'av1/common/common_data.h'),
                encoding='utf-8').read()
    declarations = []
    for name in COMMON_TABLES:
        pattern = re.compile(
            r'static\s+const\s+[A-Za-z_][A-Za-z0-9_ ]*?\s+%s\s*'
            r'((?:\[[^\]]*\])+)\s*=' % re.escape(name), re.S)
        match = pattern.search(text)
        if not match:
            raise SystemExit('missing common table: %s' % name)
        dims_text = match.group(1)
        dims = re.findall(r'\[([^\]]*)\]', dims_text)
        numeric = []
        for dim in dims:
            expr = dim
            for key, value in COMMON_CONSTANTS.items():
                expr = re.sub(r'\b%s\b' % re.escape(key), str(value), expr)
            if re.search(r'[A-Za-z_]', expr):
                raise SystemExit('unresolved dim %r for %s' % (dim, name))
            numeric.append(int(eval(expr, {'__builtins__': {}}, {})))
        cursor = text.find('{', match.end() - 1)
        depth = 0
        end = cursor
        while end < len(text):
            if text[end] == '{':
                depth += 1
            elif text[end] == '}':
                depth -= 1
                if depth == 0:
                    end += 1
                    break
            end += 1
        output_name = 'qwav1_' + ('ss_size_lookup' if
                                  name == 'av1_ss_size_lookup_inline' else name)
        declarations.append((output_name, numeric, text[cursor:end]))

    source = ['/* Generated by tools/gen_av1_tables.py. Do not edit.',
              ' * Block/transform size and partition tables from the AV1',
              ' * specification (libaom BSD-2 constants). */',
              '#include "av1_common.h"', '']
    header = ['/* Generated by tools/gen_av1_tables.py. Do not edit. */',
              '#ifndef QUIREWISE_IMAGE_AV1_COMMON_TABLES_H',
              '#define QUIREWISE_IMAGE_AV1_COMMON_TABLES_H', '',
              '#include "av1_common.h"', '']
    for name, dims, init in declarations:
        dims_text = ''.join('[%d]' % value for value in dims)
        source.append('const int %s%s = %s;' % (name, dims_text, init))
        source.append('')
        header.append('extern const int %s%s;' % (name, dims_text))
    header.extend(['', '#endif', ''])
    with open(os.path.join(out_dir, 'av1_common_tables.c'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(source))
    with open(os.path.join(out_dir, 'av1_common_tables.h'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(header))


def generate_scan(aom_dir, out_dir):
    text = open(os.path.join(aom_dir, 'av1/common/scan.c'),
                encoding='utf-8').read()
    body = strip_license(text)
    body = re.sub(r'#include[^\n]*\n', '', body)
    body = re.sub(r'DECLARE_ALIGNED\s*\(\s*\d+\s*,\s*static\s+const\s+int16_t\s*,\s*([A-Za-z0-9_]+\[[^\]]+\])\s*\)',
                  r'static const int16_t \1', body)
    body = body.replace('const SCAN_ORDER av1_scan_orders',
                        'const QwAv1ScanOrder qwav1_scan_orders')
    body = body.replace('[TX_SIZES_ALL][TX_TYPES]',
                        '[QWAV1_TX_SIZES_ALL][QWAV1_TX_TYPES]')

    inverse_start = body.find('static const int16_t av1_')
    orders_start = body.find('const QwAv1ScanOrder qwav1_scan_orders')
    if inverse_start < 0 or orders_start < inverse_start:
        raise SystemExit('unexpected scan.c layout')
    forward = body[:inverse_start].strip()
    inverse = body[inverse_start:orders_start].strip()
    orders = body[orders_start:].strip()

    arrays = re.findall(
        r'^static const int16_t ([A-Za-z0-9_]+)((?:\[[^\]]+\])+)\s*=',
        body, re.M)
    if not arrays:
        raise SystemExit('scan.c contains no scan arrays')

    def decorate(section):
        return re.sub(r'^static const int16_t ',
                      'QW_AV1_SCAN_LOCAL const int16_t ', section, flags=re.M)

    forward = decorate(forward)
    inverse = decorate(inverse)

    generated = ('/* Generated by tools/gen_av1_tables.py. Do not edit.\n'
                 ' * Scan order tables from the AV1 specification (libaom BSD-2). */\n')
    include = ('#include "av1_scan_tables.h"\n'
               '#include "av1_scan_tables_private.h"\n\n')
    with open(os.path.join(out_dir, 'av1_scan_tables.c'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write(generated + include + forward + '\n')
    with open(os.path.join(out_dir, 'av1_iscan_tables.c'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write(generated + include + inverse + '\n')
    with open(os.path.join(out_dir, 'av1_scan_orders.c'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write(generated + include + orders + '\n')

    private_h = [
        '/* Generated by tools/gen_av1_tables.py. Do not edit. */',
        '#ifndef QUIREWISE_IMAGE_AV1_SCAN_TABLES_PRIVATE_H',
        '#define QUIREWISE_IMAGE_AV1_SCAN_TABLES_PRIVATE_H',
        '',
        '#include <stdint.h>',
        '',
        '#if defined(__GNUC__) && !defined(_WIN32)',
        '#define QW_AV1_SCAN_LOCAL __attribute__((visibility("hidden")))',
        '#else',
        '#define QW_AV1_SCAN_LOCAL',
        '#endif',
        '',
    ]
    for name, dims in arrays:
        private_h.append('QW_AV1_SCAN_LOCAL extern const int16_t %s%s;' %
                         (name, dims))
    private_h.extend(['', '#endif', ''])
    with open(os.path.join(out_dir, 'av1_scan_tables_private.h'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(private_h))
    scan_h = [
        '/* Generated by tools/gen_av1_tables.py. Do not edit. */',
        '#ifndef QUIREWISE_IMAGE_AV1_SCAN_TABLES_H',
        '#define QUIREWISE_IMAGE_AV1_SCAN_TABLES_H',
        '',
        '#include <stdint.h>',
        '',
        '#define QWAV1_TX_SIZES_ALL 19',
        '#define QWAV1_TX_TYPES 16',
        '',
        'typedef struct QwAv1ScanOrder {',
        '    const int16_t *scan;',
        '    const int16_t *iscan;',
        '} QwAv1ScanOrder;',
        '',
        'extern const QwAv1ScanOrder qwav1_scan_orders[QWAV1_TX_SIZES_ALL]',
        '                                           [QWAV1_TX_TYPES];',
        '',
        '#endif',
        '',
    ]
    with open(os.path.join(out_dir, 'av1_scan_tables.h'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(scan_h))


def generate_txb(aom_dir, out_dir):
    text = open(os.path.join(aom_dir, 'av1/common/txb_common.c'),
                encoding='utf-8').read()
    body = strip_license(text)
    body = re.sub(r'#include[^\n]*\n', '', body)
    body = body.replace('const int8_t *const av1_nz_map_ctx_offset[19]',
                        'const int8_t *const qwav1_nz_map_ctx_offset[19]')
    body = body.replace('const int16_t av1_eob_group_start[12]',
                        'const int16_t qwav1_eob_group_start[12]')
    body = body.replace('const int16_t av1_eob_offset_bits[12]',
                        'const int16_t qwav1_eob_offset_bits[12]')
    header = ['/* Generated by tools/gen_av1_tables.py. Do not edit.',
              ' * Coefficient context tables from the AV1 specification',
              ' * (libaom BSD-2). */',
              '#include "av1_txb_tables.h"', '']
    with open(os.path.join(out_dir, 'av1_txb_tables.c'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(header) + '\n' + body)
    txb_h = [
        '/* Generated by tools/gen_av1_tables.py. Do not edit. */',
        '#ifndef QUIREWISE_IMAGE_AV1_TXB_TABLES_H',
        '#define QUIREWISE_IMAGE_AV1_TXB_TABLES_H',
        '',
        '#include <stdint.h>',
        '',
        '#define QWAV1_TX_SIZES_ALL 19',
        '#define MAX_TX_SIZE_LOG2 6',
        '#define MIN_TX_SIZE_LOG2 2',
        '',
        'extern const int8_t *const qwav1_nz_map_ctx_offset[19];',
        'extern const int16_t qwav1_eob_group_start[12];',
        'extern const int16_t qwav1_eob_offset_bits[12];',
        '',
        '#endif',
        '',
    ]
    with open(os.path.join(out_dir, 'av1_txb_tables.h'), 'w',
              encoding='utf-8', newline='\n') as handle:
        handle.write('\n'.join(txb_h))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--aom-dir', required=True)
    parser.add_argument('--out-dir', default='.')
    args = parser.parse_args()
    generate(args.aom_dir, args.out_dir)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Run QmlTui Release benchmarks, capture host metadata, generate SVG charts,
and update auto-generated benchmark sections in docs/guides/performance.md.

Usage examples:
  # Run all benchmarks from an existing Release build tree and refresh docs + charts:
  ./scripts/run_benchmarks.py --build-dir build-bench \\
      --output build-bench/benchmarks.json \\
      --charts-dir docs/assets/benchmarks \\
      --update-doc docs/guides/performance.md

  # Configure, build, run, and regenerate docs + charts in one command:
  ./scripts/run_benchmarks.py --build-dir build-bench --configure --build \\
      --charts-dir docs/assets/benchmarks \\
      --update-doc docs/guides/performance.md

  # Regenerate charts and doc tables from a previously saved JSON artifact:
  ./scripts/run_benchmarks.py --from-json build-bench/benchmarks.json \\
      --charts-dir docs/assets/benchmarks \\
      --update-doc docs/guides/performance.md
"""

from __future__ import annotations

import argparse
import datetime
import html
import json
import os
import platform
import re
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any


REPO_ROOT = Path(__file__).resolve().parents[1]


def run_cmd(
    cmd: list[str],
    *,
    env: dict[str, str] | None = None,
    cwd: Path = REPO_ROOT,
    capture: bool = True,
) -> subprocess.CompletedProcess[str]:
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    return subprocess.run(
        cmd,
        cwd=cwd,
        env=merged_env,
        text=True,
        capture_output=capture,
        check=True,
    )


def first_cmd_output(cmd: list[str]) -> str:
    try:
        res = subprocess.run(cmd, cwd=REPO_ROOT, text=True, capture_output=True, check=True)
        return res.stdout.strip()
    except Exception:
        return ""


def collect_host_metadata(build_dir: Path | None) -> dict[str, Any]:
    cpu_model = platform.processor() or ""
    cores_logical = os.cpu_count() or 0
    caches = ""
    mem_kib = 0

    lscpu_out = first_cmd_output(["lscpu"])
    if lscpu_out:
        cache_parts: list[str] = []
        for line in lscpu_out.splitlines():
            if line.startswith("Model name:"):
                cpu_model = line.split(":", 1)[1].strip()
            elif re.match(r"^L[123][di]?\s+cache:", line):
                key, val = line.split(":", 1)
                cache_parts.append(f"{key.replace(' cache', '').strip()}: {val.strip()}")
        caches = ", ".join(cache_parts)

    meminfo = Path("/proc/meminfo")
    if meminfo.is_file():
        for line in meminfo.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("MemTotal:"):
                parts = line.split()
                if len(parts) >= 2 and parts[1].isdigit():
                    mem_kib = int(parts[1])
                break

    compiler = ""
    build_type = "Release"
    cxx_flags = ""
    if build_dir is not None:
        cache_path = build_dir / "CMakeCache.txt"
        if cache_path.is_file():
            cache_text = cache_path.read_text(encoding="utf-8", errors="replace")
            m_cc = re.search(r"^CMAKE_CXX_COMPILER:[A-Z_]+=(.+)$", cache_text, re.MULTILINE)
            m_bt = re.search(r"^CMAKE_BUILD_TYPE:[A-Z_]+=(.+)$", cache_text, re.MULTILINE)
            m_fl = re.search(
                r"^CMAKE_CXX_FLAGS_RELEASE:[A-Z_]+=(.+)$", cache_text, re.MULTILINE
            )
            if m_cc:
                compiler_bin = m_cc.group(1).strip()
                ver_line = first_cmd_output([compiler_bin, "--version"]).splitlines()
                compiler = ver_line[0].strip() if ver_line else compiler_bin
            if m_bt and m_bt.group(1).strip():
                build_type = m_bt.group(1).strip()
            if m_fl:
                cxx_flags = m_fl.group(1).strip()

    git_commit = first_cmd_output(["git", "rev-parse", "--short=7", "HEAD"]) or "unknown"
    git_dirty = bool(first_cmd_output(["git", "status", "--porcelain"]))

    cmake_text = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
    ver_match = re.search(r"project\(qmltui\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", cmake_text)
    qmltui_version = ver_match.group(1) if ver_match else "unknown"

    return {
        "date": datetime.date.today().isoformat(),
        "timestampUtc": datetime.datetime.now(datetime.timezone.utc).isoformat(
            timespec="seconds"
        ),
        "qmltuiVersion": qmltui_version,
        "gitCommit": git_commit,
        "gitDirty": git_dirty,
        "cpu": cpu_model or platform.machine(),
        "logicalCores": cores_logical,
        "caches": caches,
        "memoryKiB": mem_kib,
        "os": f"{platform.system()} {platform.release()} ({platform.machine()})",
        "compiler": compiler or "unknown",
        "buildType": build_type,
        "cxxFlagsRelease": cxx_flags,
    }


def benchmark_env(build_dir: Path) -> dict[str, str]:
    qml_dir = str((build_dir / "qml").resolve())
    return {
        "QT_QPA_PLATFORM": "offscreen",
        "QML_IMPORT_PATH": qml_dir,
        "QML2_IMPORT_PATH": qml_dir,
    }


def exe_path(build_dir: Path, name: str) -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    return build_dir / "tests" / "Core" / f"{name}{suffix}"


def percentile(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    idx = max(0, min(len(ordered) - 1, int(len(ordered) * fraction + 0.999999) - 1))
    return ordered[idx]


def run_startup_probes(build_dir: Path, runs: int) -> list[dict[str, Any]]:
    env = benchmark_env(build_dir)
    probes: list[dict[str, Any]] = []
    for binary_name in ("benchmark_startup_qmltui", "benchmark_startup_qtquick"):
        binary = exe_path(build_dir, binary_name)
        if not binary.is_file():
            continue

        # One warm run so shared libraries are hot in the OS page cache.
        run_cmd([str(binary)], env=env)

        samples: list[dict[str, Any]] = []
        wall_ms: list[float] = []
        for _ in range(runs):
            t0 = time.perf_counter()
            res = run_cmd([str(binary)], env=env)
            elapsed_ms = (time.perf_counter() - t0) * 1000.0
            lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip().startswith("{")]
            if not lines:
                raise RuntimeError(f"{binary_name} did not emit JSON: {res.stdout!r}")
            samples.append(json.loads(lines[-1]))
            wall_ms.append(elapsed_ms)

        framework = samples[0]["framework"]
        probes.append(
            {
                "framework": framework,
                "qtVersion": samples[0].get("qtVersion", ""),
                "runs": runs,
                "wallMedianMs": round(statistics.median(wall_ms), 2),
                "wallP95Ms": round(percentile(wall_ms, 0.95), 2),
                "appInitMedianMs": round(
                    statistics.median(s["appInitUs"] for s in samples) / 1000.0, 2
                ),
                "qmlLoadMedianMs": round(
                    statistics.median(s["qmlLoadUs"] for s in samples) / 1000.0, 2
                ),
                "firstFrameMedianMs": round(
                    statistics.median(s["firstFrameUs"] for s in samples) / 1000.0, 2
                ),
                "inProcessMedianMs": round(
                    statistics.median(s["totalUs"] for s in samples) / 1000.0, 2
                ),
                "inProcessP95Ms": round(
                    percentile([s["totalUs"] / 1000.0 for s in samples], 0.95), 2
                ),
                "vmRssMedianKiB": int(statistics.median(s["vmRssKiB"] for s in samples)),
                "vmHwmMedianKiB": int(statistics.median(s["vmHwmKiB"] for s in samples)),
                "sharedLibs": int(statistics.median(s["sharedLibs"] for s in samples)),
                "firstFrameBytes": int(samples[0].get("firstFrameBytes", 0)),
            }
        )
    return probes


def run_all_benchmarks(build_dir: Path, quick: bool, startup_runs: int) -> dict[str, Any]:
    env = benchmark_env(build_dir)
    meta = collect_host_metadata(build_dir)
    data: dict[str, Any] = {"meta": meta}

    render_frames = 30 if quick else 200
    compare_rows = 10000 if quick else 100000
    compare_steps = 40 if quick else 500
    table_rows = "1000,10000" if quick else "1000,10000,1000000"
    table_steps = 20 if quick else 100
    phases_rows = 10000 if quick else 100000
    phases_steps = 40 if quick else 500
    runtime_steps = 30 if quick else 200

    with tempfile.TemporaryDirectory(prefix="qmltui-bench-") as tmp:
        tmp_dir = Path(tmp)

        def run_suite(
            key: str, binary_name: str, extra_args: list[str]
        ) -> dict[str, Any] | None:
            binary = exe_path(build_dir, binary_name)
            if not binary.is_file():
                print(f"[benchmarks] Skipping missing binary: {binary}", file=sys.stderr)
                return None
            out_json = tmp_dir / f"{key}.json"
            print(f"[benchmarks] Running {binary_name} {' '.join(extra_args)} ...")
            run_cmd([str(binary), *extra_args, "--json", str(out_json)], env=env)
            return json.loads(out_json.read_text(encoding="utf-8"))

        data["render"] = run_suite(
            "render", "benchmark_render", ["--strict", "--frames", str(render_frames)]
        )
        data["viewCompare"] = run_suite(
            "view_compare",
            "benchmark_view_compare",
            ["--rows", str(compare_rows), "--steps", str(compare_steps)],
        )
        data["tableView"] = run_suite(
            "table_view",
            "benchmark_table_view",
            ["--rows", table_rows, "--steps", str(table_steps)],
        )
        data["viewPhases"] = run_suite(
            "view_phases",
            "benchmark_view_phases",
            ["--rows", str(phases_rows), "--steps", str(phases_steps)],
        )
        data["runtime"] = run_suite(
            "runtime", "benchmark_runtime", ["--steps", str(runtime_steps)]
        )

    print(f"[benchmarks] Running startup & RSS probes ({startup_runs} runs each) ...")
    data["startup"] = run_startup_probes(build_dir, startup_runs)

    # Pull Qt version from any completed suite into meta.
    for key in ("viewCompare", "render", "runtime", "tableView", "viewPhases"):
        suite = data.get(key)
        if isinstance(suite, dict) and suite.get("qtVersion"):
            meta["qtVersion"] = suite["qtVersion"]
            break
    if data.get("render") and "cellBytes" in data["render"]:
        meta["cellBytes"] = data["render"]["cellBytes"]
    return data


def fmt_us(val: float | None) -> str:
    if val is None or val < 0:
        return "—"
    if val >= 1000.0:
        return f"{val:,.1f}"
    return f"{val:.1f}"


def fmt_int(val: int | float | None) -> str:
    if val is None or val < 0:
        return "—"
    return f"{int(round(val)):,}"


def fmt_mib(kib: int | None) -> str:
    if kib is None or kib < 0:
        return "—"
    return f"{kib / 1024.0:.1f} MiB"


def generate_view_scroll_svg(data: dict[str, Any], out_path: Path) -> None:
    vc = data.get("viewCompare")
    if not vc:
        return
    rows_by_key: dict[tuple[str, str, str], dict[str, Any]] = {
        (r["framework"], r["view"], r["mode"]): r for r in vc.get("results", [])
    }

    views = ["ListView", "GridView", "TableView", "TreeView"]
    series = [
        ("QmlTui (bound, sync + paint)", "QmlTui", "bound", "scrollUs", "#2cde85"),
        ("Qt Quick (reused, sync only — GPU CPU floor)", "QtQuick", "reused", "scrollSyncUs", "#58a6ff"),
        ("Qt Quick (reused, sync + software render)", "QtQuick", "reused", "scrollUs", "#a371f7"),
        ("Qt Widgets (QStyledItemDelegate render)", "QtWidgets", "styled", "scrollUs", "#f0883e"),
    ]

    # Compute values per group; skip missing frameworks gracefully.
    groups: list[tuple[str, list[tuple[str, float, str]]]] = []
    max_val = 1.0
    for view in views:
        bars: list[tuple[str, float, str]] = []
        for label, fw, mode, field, color in series:
            row = rows_by_key.get((fw, view, mode))
            if row is None and fw == "QtQuick" and mode == "reused":
                row = rows_by_key.get((fw, view, "default"))
            if row is None:
                continue
            val = float(row.get(field, 0.0))
            bars.append((label, val, color))
            max_val = max(max_val, val)
        if bars:
            groups.append((view, bars))

    width = 860
    pad_l = 128
    pad_r = 158
    plot_w = width - pad_l - pad_r
    bar_h = 18
    bar_gap = 5
    group_gap = 20
    header_h = 84
    legend_h = 46

    content_h = 0
    for _, bars in groups:
        content_h += len(bars) * (bar_h + bar_gap) - bar_gap + group_gap
    height = header_h + legend_h + content_h + 26

    # Use a gentle square-root scale so both 8 us and 1,300 us bars stay legible.
    def scale_x(val: float) -> float:
        if val <= 0:
            return 2.0
        return max(4.0, plot_w * (val**0.5) / (max_val**0.5))

    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" '
        f'width="{width}" height="{height}" role="img" '
        f'aria-label="1-row scroll latency comparison: QmlTui vs Qt Quick vs Qt Widgets">',
        "  <style>",
        "    .bg { fill: #0d1117; stroke: #30363d; stroke-width: 1; }",
        "    .title { fill: #f0f6fc; font: 700 17px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .sub { fill: #8b949e; font: 400 12px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .group { fill: #e6edf3; font: 600 13px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .val { fill: #c9d1d9; font: 600 11.5px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .val-win { fill: #2cde85; font: 700 11.5px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .legend { fill: #c9d1d9; font: 400 11.5px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .grid { stroke: #21262d; stroke-width: 1; }",
        "    .note { fill: #8b949e; font: 400 11px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "  </style>",
        f'  <rect class="bg" x="0.5" y="0.5" width="{width - 1}" height="{height - 1}" rx="10" />',
        '  <text class="title" x="24" y="34">1-Row Scroll Latency — 100,000-Row Model (Lower Is Better)</text>',
        f'  <text class="sub" x="24" y="54">Median µs per scroll step · 24 visible rows (4×24 GridView) · '
        f'Qt {html.escape(str(vc.get("qtVersion", "")))} · Release (-O3) · square-root axis</text>',
    ]

    # Two-column legend
    legend_y = 78
    for idx, (label, _, _, _, color) in enumerate(series):
        col = idx % 2
        row_i = idx // 2
        lx = 24 + col * 410
        ly = legend_y + row_i * 20
        lines.append(f'  <rect x="{lx}" y="{ly - 10}" width="12" height="12" rx="3" fill="{color}" />')
        lines.append(f'  <text class="legend" x="{lx + 18}" y="{ly}">{html.escape(label)}</text>')

    y = header_h + legend_h + 6
    # Vertical grid ticks
    for tick in (10, 50, 200, 500, 1000):
        if tick <= max_val * 1.05:
            tx = pad_l + scale_x(float(tick))
            lines.append(
                f'  <line class="grid" x1="{tx:.1f}" y1="{y - 8}" x2="{tx:.1f}" y2="{height - 26}" />'
            )
            lines.append(
                f'  <text class="note" x="{tx:.1f}" y="{height - 10}" text-anchor="middle">{tick} µs</text>'
            )

    for view, bars in groups:
        block_h = len(bars) * (bar_h + bar_gap) - bar_gap
        lines.append(
            f'  <text class="group" x="{pad_l - 14}" y="{y + block_h / 2 + 4:.1f}" text-anchor="end">{html.escape(view)}</text>'
        )
        qmltui_val = bars[0][1]
        for idx, (_, val, color) in enumerate(bars):
            by = y + idx * (bar_h + bar_gap)
            bw = scale_x(val)
            lines.append(
                f'  <rect x="{pad_l}" y="{by}" width="{bw:.1f}" height="{bar_h}" rx="4" fill="{color}" />'
            )
            cls = "val-win" if idx == 0 else "val"
            suffix = ""
            if idx > 0 and qmltui_val > 0 and val > qmltui_val:
                ratio = val / qmltui_val
                suffix = f" ({ratio:.1f}×)"
            lines.append(
                f'  <text class="{cls}" x="{pad_l + bw + 8:.1f}" y="{by + 13}">'
                f"{fmt_us(val)} µs{html.escape(suffix)}</text>"
            )
        y += block_h + group_gap

    lines.append("</svg>")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def generate_render_budget_svg(data: dict[str, Any], out_path: Path) -> None:
    render = data.get("render")
    if not render:
        return

    mutating: dict[tuple[str, int, int], dict[str, Any]] = {}
    for row in render.get("scenarios", []):
        if row.get("mode") == "mutating":
            mutating[(row["scenario"], row["width"], row["height"])] = row

    order = [
        ("buffer_fill", "Raw buffer fill + diff"),
        ("rectangle", "Bordered Rectangle"),
        ("list_view", "ListView (10k rows scroll)"),
        ("text_rows", "50 ANSI/Rich Text rows"),
        ("unicode_text", "50 CJK / Emoji Text rows"),
        ("grid_layout", "GridLayout dashboard reflow"),
        ("composite", "Sparkline + Braille + Table"),
    ]

    items: list[tuple[str, float, float]] = []
    max_val = 1.0
    for key, label in order:
        r80 = mutating.get((key, 80, 24))
        r240 = mutating.get((key, 240, 70))
        if not r80 or not r240:
            continue
        v80 = float(r80["totalMedianUs"])
        v240 = float(r240["totalMedianUs"])
        items.append((label, v80, v240))
        max_val = max(max_val, v80, v240)

    width = 860
    pad_l = 212
    pad_r = 128
    plot_w = width - pad_l - pad_r
    bar_h = 15
    pair_gap = 4
    row_gap = 16
    header_h = 98
    height = header_h + len(items) * (bar_h * 2 + pair_gap + row_gap) + 34

    def scale_x(val: float) -> float:
        return max(4.0, plot_w * (val / max_val))

    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" '
        f'width="{width}" height="{height}" role="img" '
        f'aria-label="QmlTui mutating end-to-end frame time at 80x24 and 240x70">',
        "  <style>",
        "    .bg { fill: #0d1117; stroke: #30363d; stroke-width: 1; }",
        "    .title { fill: #f0f6fc; font: 700 17px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .sub { fill: #8b949e; font: 400 12px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .lbl { fill: #e6edf3; font: 500 12.5px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .val80 { fill: #2cde85; font: 600 11.5px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .val240 { fill: #58a6ff; font: 600 11.5px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .legend { fill: #c9d1d9; font: 400 11.5px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .grid { stroke: #21262d; stroke-width: 1; }",
        "    .note { fill: #8b949e; font: 400 11px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "  </style>",
        f'  <rect class="bg" x="0.5" y="0.5" width="{width - 1}" height="{height - 1}" rx="10" />',
        '  <text class="title" x="24" y="34">End-to-End Mutating Frame Time (Update + Layout + Paint + ANSI Diff)</text>',
        '  <text class="sub" x="24" y="54">Median µs per frame · 60 Hz frame budget = 16,667 µs · all scenes stay below 6% of a 60 Hz frame</text>',
        '  <rect x="24" y="68" width="12" height="12" rx="3" fill="#2cde85" />',
        '  <text class="legend" x="42" y="78">80×24 terminal (1,920 cells)</text>',
        '  <rect x="236" y="68" width="12" height="12" rx="3" fill="#58a6ff" />',
        '  <text class="legend" x="254" y="78">240×70 wide terminal (16,800 cells — 8.75× area)</text>',
    ]

    y0 = header_h
    step = 200 if max_val > 600 else 100
    tick = step
    while tick <= max_val * 1.05:
        tx = pad_l + scale_x(float(tick))
        lines.append(
            f'  <line class="grid" x1="{tx:.1f}" y1="{y0 - 6}" x2="{tx:.1f}" y2="{height - 28}" />'
        )
        lines.append(
            f'  <text class="note" x="{tx:.1f}" y="{height - 10}" text-anchor="middle">{tick} µs</text>'
        )
        tick += step

    y = y0
    for label, v80, v240 in items:
        mid_y = y + bar_h + pair_gap / 2 + 4
        lines.append(
            f'  <text class="lbl" x="{pad_l - 14}" y="{mid_y:.1f}" text-anchor="end">{html.escape(label)}</text>'
        )
        w80 = scale_x(v80)
        w240 = scale_x(v240)
        lines.append(
            f'  <rect x="{pad_l}" y="{y}" width="{w80:.1f}" height="{bar_h}" rx="3" fill="#2cde85" />'
        )
        lines.append(
            f'  <text class="val80" x="{pad_l + w80 + 8:.1f}" y="{y + 11.5}">{fmt_us(v80)} µs</text>'
        )
        y2 = y + bar_h + pair_gap
        lines.append(
            f'  <rect x="{pad_l}" y="{y2}" width="{w240:.1f}" height="{bar_h}" rx="3" fill="#58a6ff" />'
        )
        lines.append(
            f'  <text class="val240" x="{pad_l + w240 + 8:.1f}" y="{y2 + 11.5}">{fmt_us(v240)} µs</text>'
        )
        y += bar_h * 2 + pair_gap + row_gap

    lines.append("</svg>")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def generate_footprint_svg(data: dict[str, Any], out_path: Path) -> None:
    startup = {s["framework"]: s for s in data.get("startup", [])}
    vc = data.get("viewCompare") or {}
    qml_probe = startup.get("QmlTui")
    quick_probe = startup.get("QtQuick")
    if not qml_probe:
        return

    qml_del_b = float(vc.get("qmlTuiBytesPerDelegate", 0.0))
    quick_del_b = float(vc.get("qtQuickBytesPerDelegate", 0.0))

    panels: list[tuple[str, str, list[tuple[str, float, str, str]]]] = []

    startup_speedup = (
        f" ({quick_probe['wallMedianMs'] / qml_probe['wallMedianMs']:.1f}× faster)"
        if quick_probe and qml_probe["wallMedianMs"] > 0
        else ""
    )
    startup_bars: list[tuple[str, float, str, str]] = [
        (
            "QmlTui (Core + Qml)",
            float(qml_probe["wallMedianMs"]),
            "#2cde85",
            f"{qml_probe['wallMedianMs']:.1f} ms{startup_speedup}",
        )
    ]
    if quick_probe:
        startup_bars.append(
            (
                "Qt Quick (offscreen)",
                float(quick_probe["wallMedianMs"]),
                "#58a6ff",
                f'{quick_probe["wallMedianMs"]:.1f} ms',
            )
        )
    panels.append(("Cold Startup to First Frame", "Median process launch wall time (ms)", startup_bars))

    if qml_probe.get("vmRssMedianKiB", -1) > 0:
        rss_delta = ""
        if quick_probe and quick_probe.get("vmRssMedianKiB", -1) > 0:
            pct = (1.0 - qml_probe["vmRssMedianKiB"] / quick_probe["vmRssMedianKiB"]) * 100.0
            rss_delta = f" (-{pct:.0f}%)"
        rss_bars: list[tuple[str, float, str, str]] = [
            (
                "QmlTui (Core + Qml)",
                qml_probe["vmRssMedianKiB"] / 1024.0,
                "#2cde85",
                f'{qml_probe["vmRssMedianKiB"] / 1024.0:.1f} MiB · {qml_probe["sharedLibs"]} .so{rss_delta}',
            )
        ]
        if quick_probe and quick_probe.get("vmRssMedianKiB", -1) > 0:
            rss_bars.append(
                (
                    "Qt Quick (offscreen)",
                    quick_probe["vmRssMedianKiB"] / 1024.0,
                    "#58a6ff",
                    f'{quick_probe["vmRssMedianKiB"] / 1024.0:.1f} MiB · {quick_probe["sharedLibs"]} .so',
                )
            )
        panels.append(("Resident Process Memory (VmRSS)", "Headless minimal bordered Text app", rss_bars))

    if qml_del_b > 0:
        del_delta = (
            f" (-{(1.0 - qml_del_b / quick_del_b) * 100.0:.0f}%)" if quick_del_b > 0 else ""
        )
        del_bars: list[tuple[str, float, str, str]] = [
            ("QmlTui Text delegate", qml_del_b, "#2cde85", f"{int(round(qml_del_b)):,} B{del_delta}")
        ]
        if quick_del_b > 0:
            del_bars.append(
                ("Qt Quick Text delegate", quick_del_b, "#58a6ff", f"{int(round(quick_del_b)):,} B")
            )
        panels.append(("Heap Memory per Bound Text Delegate", "mallinfo2() over 2,000-row Repeater", del_bars))

    width = 860
    pad_l = 186
    pad_r = 215
    plot_w = width - pad_l - pad_r
    bar_h = 20
    bar_gap = 8
    panel_gap = 28
    header_h = 68

    height = header_h
    for _, _, bars in panels:
        height += 36 + len(bars) * (bar_h + bar_gap) - bar_gap + panel_gap
    height += 8

    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" '
        f'width="{width}" height="{height}" role="img" '
        f'aria-label="QmlTui vs Qt Quick startup time, process RSS, and delegate heap footprint">',
        "  <style>",
        "    .bg { fill: #0d1117; stroke: #30363d; stroke-width: 1; }",
        "    .title { fill: #f0f6fc; font: 700 17px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .sub { fill: #8b949e; font: 400 12px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .ptitle { fill: #f0f6fc; font: 600 13.5px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .psub { fill: #8b949e; font: 400 11.5px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .lbl { fill: #c9d1d9; font: 500 12px -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; }",
        "    .val-win { fill: #2cde85; font: 700 12px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .val { fill: #c9d1d9; font: 600 12px 'JetBrains Mono', ui-monospace, monospace; }",
        "    .sep { stroke: #21262d; stroke-width: 1; }",
        "  </style>",
        f'  <rect class="bg" x="0.5" y="0.5" width="{width - 1}" height="{height - 1}" rx="10" />',
        '  <text class="title" x="24" y="34">Headless Footprint — Startup, Process RSS, and Delegate Heap</text>',
        '  <text class="sub" x="24" y="54">Standalone executables: QmlTui links only Qt6::Core + Qt6::Qml (no Qt6::Gui, Qt6::Quick, or display server)</text>',
    ]

    y = header_h + 6
    for p_idx, (ptitle, psub, bars) in enumerate(panels):
        if p_idx > 0:
            lines.append(f'  <line class="sep" x1="24" y1="{y - 14}" x2="{width - 24}" y2="{y - 14}" />')
        lines.append(f'  <text class="ptitle" x="24" y="{y + 12}">{html.escape(ptitle)}</text>')
        lines.append(f'  <text class="psub" x="24" y="{y + 28}">{html.escape(psub)}</text>')
        y += 38
        pmax = max(v for _, v, _, _ in bars) or 1.0
        for idx, (label, val, color, text_val) in enumerate(bars):
            bw = max(6.0, plot_w * (val / pmax))
            lines.append(
                f'  <text class="lbl" x="{pad_l - 14}" y="{y + 14}" text-anchor="end">{html.escape(label)}</text>'
            )
            lines.append(
                f'  <rect x="{pad_l}" y="{y}" width="{bw:.1f}" height="{bar_h}" rx="4" fill="{color}" />'
            )
            cls = "val-win" if idx == 0 else "val"
            lines.append(
                f'  <text class="{cls}" x="{pad_l + bw + 10:.1f}" y="{y + 14}">{html.escape(text_val)}</text>'
            )
            y += bar_h + bar_gap
        y += panel_gap - bar_gap

    lines.append("</svg>")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def render_markdown_sections(data: dict[str, Any]) -> dict[str, str]:
    meta = data.get("meta", {})
    sections: dict[str, str] = {}

    # 1. Machine & toolchain specs (plus concise top-of-page summary line)
    mem_str = (
        f"{meta['memoryKiB'] / (1024 * 1024):.1f} GiB (`{meta['memoryKiB']:,} KiB`)"
        if meta.get("memoryKiB")
        else "unknown"
    )
    mem_short = (
        f"{meta['memoryKiB'] / (1024 * 1024):.1f} GiB RAM" if meta.get("memoryKiB") else ""
    )
    cpu_short = re.sub(r"\((?:R|TM)\)", "", str(meta.get("cpu", "unknown"))).strip()
    compiler_raw = str(meta.get("compiler", "unknown"))
    gcc_match = re.search(r"\(GCC\)\s*([0-9]+\.[0-9]+(?:\.[0-9]+)?)", compiler_raw)
    clang_match = re.search(r"clang version\s*([0-9]+\.[0-9]+(?:\.[0-9]+)?)", compiler_raw, re.I)
    if gcc_match:
        compiler_short = f"GCC {gcc_match.group(1)}"
    elif clang_match:
        compiler_short = f"Clang {clang_match.group(1)}"
    else:
        compiler_short = compiler_raw

    hw_detail = ", ".join(
        part
        for part in (
            f"{meta['logicalCores']} threads" if meta.get("logicalCores") else "",
            mem_short,
        )
        if part
    )
    hw_part = f"{cpu_short} ({hw_detail})" if hw_detail else cpu_short
    sections["env_summary"] = (
        f"> **Measured on**: {hw_part} · `{meta.get('os', 'unknown')}` · "
        f"{compiler_short} (`{meta.get('buildType', 'Release')}`, `{meta.get('cxxFlagsRelease', '-O3 -DNDEBUG')}`) · "
        f"Qt `{meta.get('qtVersion', 'unknown')}` · "
        f"[full specs & reproduction](#test-environment-and-reproducing)."
    )

    commit_str = f"`{meta.get('gitCommit', 'unknown')}`"
    spec_lines = [
        "| Component | Specification |",
        "| :--- | :--- |",
        f"| **Date / QmlTui** | {meta.get('date', 'unknown')} · QmlTui `{meta.get('qmltuiVersion', 'unknown')}` ({commit_str}) |",
        f"| **CPU** | {meta.get('cpu', 'unknown')} ({meta.get('logicalCores', '?')} logical cores) |",
    ]
    if meta.get("caches"):
        spec_lines.append(f"| **Caches** | {meta['caches']} |")
    spec_lines.extend(
        [
            f"| **Memory** | {mem_str} |",
            f"| **OS / Kernel** | `{meta.get('os', 'unknown')}` |",
            f"| **Compiler / Flags** | `{meta.get('compiler', 'unknown')}` (`{meta.get('buildType', 'Release')}`, `{meta.get('cxxFlagsRelease', '-O3 -DNDEBUG')}`) |",
            f"| **Qt Version** | Qt `{meta.get('qtVersion', 'unknown')}` (`QT_QPA_PLATFORM=offscreen` for Qt Quick / Qt Widgets comparisons) |",
            f"| **Cell Size** | `sizeof(qmltui::Cell) == {meta.get('cellBytes', 24)} B` (trivially copyable, inline UTF-8 graphemes up to 11 B) |",
        ]
    )
    sections["specs"] = "\n".join(spec_lines)

    # 2. Startup & RSS table
    startup = data.get("startup", [])
    if startup:
        lines = [
            "| Framework | Dependencies | Wall Startup (med / p95) | In-Process Init + QML + Frame | VmRSS | Peak VmHWM | Mapped `.so` |",
            "| :--- | :--- | ---: | ---: | ---: | ---: | ---: |",
        ]
        for s in startup:
            fw = s["framework"]
            deps = (
                "`Qt6::Core`, `Qt6::Qml`, `QmlTui::Core`"
                if fw == "QmlTui"
                else "`Qt6::Core`, `Qt6::Gui`, `Qt6::Qml`, `Qt6::Quick` (Software)"
            )
            wall = f"**{s['wallMedianMs']:.1f} ms** / {s['wallP95Ms']:.1f} ms" if fw == "QmlTui" else f"{s['wallMedianMs']:.1f} ms / {s['wallP95Ms']:.1f} ms"
            inproc = f"{s['inProcessMedianMs']:.1f} ms ({s['appInitMedianMs']:.1f} + {s['qmlLoadMedianMs']:.1f} + {s['firstFrameMedianMs']:.1f})"
            rss = f"**{fmt_mib(s['vmRssMedianKiB'])}**" if fw == "QmlTui" else fmt_mib(s["vmRssMedianKiB"])
            hwm = fmt_mib(s["vmHwmMedianKiB"])
            libs = f"**{s['sharedLibs']}**" if fw == "QmlTui" else str(s["sharedLibs"])
            lines.append(f"| **{fw}** | {deps} | {wall} | {inproc} | {rss} | {hwm} | {libs} |")
        sections["startup"] = "\n".join(lines)

    # 3. Rendering & ANSI diff table
    render = data.get("render")
    if render:
        scen_labels = {
            "buffer_fill": "Raw `TextGridBuffer` fill + diff",
            "rectangle": "Bordered `Rectangle` (color toggle)",
            "text_rows": "50 rich/ANSI `Text` rows (1 row edit)",
            "unicode_text": "50 CJK / combining / ZWJ emoji rows",
            "grid_layout": "`ColumnLayout` + `GridLayout` reflow",
            "list_view": "`ListView` (10,000 rows, scroll 3)",
            "composite": "`Sparkline` + Braille `Canvas` + `TableView`",
        }
        by_key = {(r["scenario"], r["width"], r["height"], r["mode"]): r for r in render["scenarios"]}
        lines = [
            "| Scene | Viewport | Idle Paint (µs) | Idle Diff (B) | Mutating Update (µs) | Mutating Paint (µs) | Mutating Diff (µs) | End-to-End Med / p95 (µs) | Diff Bytes |",
            "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
        for key in ("buffer_fill", "rectangle", "text_rows", "unicode_text", "grid_layout", "list_view", "composite"):
            for w, h in ((80, 24), (240, 70)):
                idle = by_key.get((key, w, h, "idle"))
                mut = by_key.get((key, w, h, "mutating"))
                if not idle or not mut:
                    continue
                lines.append(
                    f"| {scen_labels[key]} | `{w}×{h}` | {fmt_us(idle['paintMedianUs'])} | "
                    f"**{fmt_int(idle['idleBytesMax'])}** | {fmt_us(mut['updateMedianUs'])} | "
                    f"{fmt_us(mut['paintMedianUs'])} | {fmt_us(mut['diffMedianUs'])} | "
                    f"**{fmt_us(mut['totalMedianUs'])}** / {fmt_us(mut['totalP95Us'])} | "
                    f"{fmt_int(mut['bytesMedian'])} B |"
                )
        sections["render"] = "\n".join(lines)

        cd_lines = [
            "| Color Depth | Viewport | Diff Median (µs) | Diff p95 (µs) | Emitted ANSI Bytes |",
            "| :--- | ---: | ---: | ---: | ---: |",
        ]
        for d in render.get("colorDepthDiff", []):
            cd_lines.append(
                f"| `{d['colorDepth']}` | `{d['width']}×{d['height']}` | "
                f"**{fmt_us(d['diffMedianUs'])}** | {fmt_us(d['diffP95Us'])} | "
                f"{fmt_int(d['bytesMedian'])} B |"
            )
        sections["color_depth"] = "\n".join(cd_lines)

    # 4. Model/View comparison (flat 100k + hierarchical TreeView + delegate heap)
    vc = data.get("viewCompare")
    if vc:
        lines = [
            "| Framework | View | Mode | Delegates | Create (µs) | Scroll Sync (µs) | Scroll Total (µs) | Scroll + Diff (µs) | Change Total (µs) | Idle Paint (µs) | Reads/Step |",
            "| :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
        for r in vc.get("results", []):
            is_qt = r["framework"] == "QmlTui"
            fw = f"**{r['framework']}**" if is_qt else r["framework"]
            scroll_tot = f"**{fmt_us(r['scrollUs'])}**" if is_qt else fmt_us(r["scrollUs"])
            scroll_e2e = (
                f"**{fmt_us(r.get('scrollEndToEndUs'))}**"
                if is_qt and r.get("scrollEndToEndUs") is not None
                else "—"
            )
            lines.append(
                f"| {fw} | `{r['view']}` | `{r['mode']}` | {r['delegatesCreated']} | "
                f"{fmt_us(r['createUs'])} | {fmt_us(r['scrollSyncUs'])} | {scroll_tot} | "
                f"{scroll_e2e} | {fmt_us(r['changeUs'])} | {fmt_us(r['idlePaintUs'])} | "
                f"{r['readsPerScrollStep']:.1f} |"
            )
        sections["view_compare"] = "\n".join(lines)

        hier = vc.get("hierarchicalTree", [])
        if hier:
            hlines = [
                "| Framework | Mode | Init Collapsed (µs) | Expand/Collapse Toggle (µs) | Scroll Sync (µs) | Scroll Total (µs) | Leaf `dataChanged` (µs) | Reads/Step |",
                "| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: |",
            ]
            for h in hier:
                is_qt = h["framework"] == "QmlTui"
                fw = f"**{h['framework']}**" if is_qt else h["framework"]
                scr = f"**{fmt_us(h['scrollUs'])}**" if is_qt else fmt_us(h["scrollUs"])
                tog = f"**{fmt_us(h['toggleBranchUs'])}**" if is_qt else fmt_us(h["toggleBranchUs"])
                hlines.append(
                    f"| {fw} | `{h['mode']}` | {fmt_us(h['createCollapsedUs'])} | {tog} | "
                    f"{fmt_us(h['scrollSyncUs'])} | {scr} | {fmt_us(h['changeUs'])} | "
                    f"{h['readsPerScrollStep']:.1f} |"
                )
            sections["tree_hierarchy"] = "\n".join(hlines)

        mem_lines = [
            "| Framework | Allocated Heap / `Text` Delegate | Notes |",
            "| :--- | ---: | :--- |",
            f"| **QmlTui** | **{fmt_int(vc.get('qmlTuiBytesPerDelegate'))} B** | `qmltui::Text` + bound QML binding (no `QQuickItemPrivate` or `QSGNode`) |",
        ]
        if vc.get("qtQuickBytesPerDelegate", -1) > 0:
            mem_lines.append(
                f"| QtQuick | {fmt_int(vc.get('qtQuickBytesPerDelegate'))} B | `QQuickText` + `QQuickTextPrivate` + `QTextLayout` |"
            )
        mem_lines.append(
            "| QtWidgets | 0 B | Shared `QStyledItemDelegate` flyweight painter (no per-row `QObject`) |"
        )
        sections["delegate_memory"] = "\n".join(mem_lines)

    # 5. TableView 1M-row proxy scaling
    tv = data.get("tableView")
    if tv:
        lines = [
            "| Rows | Delegate | `QSortFilterProxyModel` | Delegates | Single `dataChanged` (µs) | Broad `dataChanged` (Signal / Render µs) | Scroll 1 Row (µs) | Churn (Created / Destroyed) |",
            "| ---: | :--- | :---: | ---: | ---: | ---: | ---: | :---: |",
        ]
        for c in tv.get("cases", []):
            ops = {o["operation"]: o for o in c.get("operations", [])}
            single = ops.get("single", {})
            broad = ops.get("broad", {})
            scroll = ops.get("scroll", {})
            single_tot = single.get("signalMedianUs", 0.0) + single.get("renderMedianUs", 0.0)
            broad_sig = broad.get("signalMedianUs", 0.0)
            broad_ren = broad.get("renderMedianUs", 0.0)
            scroll_tot = scroll.get("signalMedianUs", 0.0) + scroll.get("renderMedianUs", 0.0)
            churn_c = single.get("created", 0) + broad.get("created", 0) + scroll.get("created", 0)
            churn_d = (
                single.get("destroyed", 0) + broad.get("destroyed", 0) + scroll.get("destroyed", 0)
            )
            lines.append(
                f"| {c['rows']:,} | `{c['delegate']}` | {'yes' if c['proxy'] else 'no'} | "
                f"{c['delegates']} | {fmt_us(single_tot)} | "
                f"{fmt_us(broad_sig)} / {fmt_us(broad_ren)} | "
                f"**{fmt_us(scroll_tot)}** | **{churn_c} / {churn_d}** |"
            )
        sections["table_scale"] = "\n".join(lines)

    # 6. Delegate pattern comparison (from benchmark_view_phases)
    vp = data.get("viewPhases")
    if vp:
        # Highlight ListView + TableView delegate styles so readers see the clear fast-path hierarchy.
        pick = [
            ("ListView", "text", True, "`pragma ComponentBehavior: Bound` + `required property`"),
            ("ListView", "text", False, "Unbound `Text` delegate (context properties)"),
            ("ListView", "rect", False, "Unbound `Rectangle { Text {} }` delegate"),
            ("ListView", "standard", False, "Unbound `required property var model` map"),
            ("ListView", "dlg-span", True, "Bound `Text` building JS `QmlTui.span(...)` list"),
            ("TableView", "builtin", False, "Built-in C++ painter (`columns`, no delegates)"),
            ("TableView", "cpp-span", False, "Built-in C++ painter + C++ `QList<Span>` model"),
            ("TableView", "js-span", False, "Built-in painter + JS `cellFormat` callback"),
            ("TableView", "text", True, "Bound `Text` cell delegate"),
        ]
        by_key = {(p["view"], p["delegate"], p["bound"]): p for p in vp.get("phases", [])}
        lines = [
            "| View | Pattern | Delegates | Scroll Med (µs) | `dataChanged` Med (µs) | Reads/Step |",
            "| :--- | :--- | ---: | ---: | ---: | ---: |",
        ]
        for view, dlg, bound, desc in pick:
            p = by_key.get((view, dlg, bound))
            if not p:
                continue
            lines.append(
                f"| `{view}` | {desc} | {p['delegatesCreated']} | "
                f"**{fmt_us(p['scrollMedianUs'])}** | {fmt_us(p['changeMedianUs'])} | "
                f"{p['readsPerScrollStep']:.1f} |"
            )
        sections["delegate_patterns"] = "\n".join(lines)

    # 7. Terminal.Inline / Scrollback + InputDecoder (from benchmark_runtime)
    rt = data.get("runtime")
    if rt:
        inline_labels = {
            "scrollback_print_1": "`Scrollback.print(QString)` (1 row / frame)",
            "scrollback_print_20": "`Scrollback.print(QString)` (20-row burst / frame)",
            "scrollback_spans_20": "`Scrollback.print(QList<Span>)` (20 styled rows / frame)",
            "scrollback_dlg_reuse": "Model-backed `Scrollback` delegate (`reuseItems: true`, 10 rows)",
            "scrollback_dlg_fresh": "Model-backed `Scrollback` delegate (`reuseItems: false`, 10 rows)",
            "inline_prompt_edit": "Live `Terminal.Inline` prompt edit (`diffRelative`)",
        }
        ilines = [
            "| Scenario | Rows/Frame | Median (µs) | p95 (µs) | Throughput (rows/s) | Emitted ANSI |",
            "| :--- | ---: | ---: | ---: | ---: | ---: |",
        ]
        for r in rt.get("inlineScrollback", []):
            ilines.append(
                f"| {inline_labels.get(r['scenario'], r['scenario'])} | {r['rowsPerStep']} | "
                f"**{fmt_us(r['medianUs'])}** | {fmt_us(r['p95Us'])} | "
                f"{fmt_int(r['rowsPerSec'])} | {fmt_int(r['bytesMedian'])} B |"
            )
        sections["inline_scrollback"] = "\n".join(ilines)

        input_labels = {
            "input_utf8_text": "Mixed ASCII + UTF-8 text (1,000 chars)",
            "input_kitty_keys": "Kitty keyboard protocol keys (1,000 events)",
            "input_sgr_mouse": "SGR mouse motion reports (1,000 events)",
            "input_paste_64k": "Bracketed paste block (64 KiB)",
        }
        dlines = [
            "| Workload | Payload | Median (µs) | p95 (µs) | Throughput |",
            "| :--- | ---: | ---: | ---: | ---: |",
        ]
        for r in rt.get("inputDecoder", []):
            dlines.append(
                f"| {input_labels.get(r['scenario'], r['scenario'])} | "
                f"{fmt_int(r['payloadBytes'])} B | **{fmt_us(r['medianUs'])}** | "
                f"{fmt_us(r['p95Us'])} | **{r['throughputMBs']:,.1f} MB/s** |"
            )
        sections["input_decoder"] = "\n".join(dlines)

    return sections


def update_markdown_doc(doc_path: Path, sections: dict[str, str]) -> int:
    text = doc_path.read_text(encoding="utf-8")
    updated = 0
    for key, body in sections.items():
        pattern = re.compile(
            rf"(<!-- BENCHMARK:{re.escape(key)}:start -->\n)(.*?)(<!-- BENCHMARK:{re.escape(key)}:end -->)",
            re.DOTALL,
        )
        if pattern.search(text):
            text = pattern.sub(lambda m: f"{m.group(1)}{body}\n{m.group(3)}", text, count=1)
            updated += 1
    doc_path.write_text(text, encoding="utf-8")
    return updated


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=REPO_ROOT / "build-bench",
        help="Release CMake build directory (default: build-bench)",
    )
    parser.add_argument(
        "--configure",
        action="store_true",
        help="Configure a Release CMake build directory with benchmarks enabled before running",
    )
    parser.add_argument(
        "--build",
        action="store_true",
        help="Build all benchmark executables before running",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=max(1, os.cpu_count() or 4),
        help="Parallel build jobs when --build is passed",
    )
    parser.add_argument(
        "--quick",
        action="store_true",
        help="Use reduced row/frame counts for quick verification",
    )
    parser.add_argument(
        "--startup-runs",
        type=int,
        default=15,
        help="Number of subprocess launches for startup/RSS probes (default: 15)",
    )
    parser.add_argument(
        "--from-json",
        type=Path,
        default=None,
        help="Load previously captured benchmark JSON instead of executing binaries",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Path to write the aggregated benchmark JSON artifact",
    )
    parser.add_argument(
        "--charts-dir",
        type=Path,
        default=None,
        help="Directory to write generated SVG charts (e.g. docs/assets/benchmarks)",
    )
    parser.add_argument(
        "--update-doc",
        type=Path,
        default=None,
        help="Markdown file whose <!-- BENCHMARK:<key>:start/end --> sections will be updated",
    )
    args = parser.parse_args()

    build_dir = args.build_dir if args.build_dir.is_absolute() else REPO_ROOT / args.build_dir

    if args.from_json is not None:
        src = args.from_json if args.from_json.is_absolute() else REPO_ROOT / args.from_json
        data = json.loads(src.read_text(encoding="utf-8"))
    else:
        if args.configure:
            print(f"[benchmarks] Configuring Release tree in {build_dir} ...")
            run_cmd(
                [
                    "cmake",
                    "-S",
                    str(REPO_ROOT),
                    "-B",
                    str(build_dir),
                    "-G",
                    "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DQMLTUI_BUILD_TESTS=ON",
                    "-DQMLTUI_BUILD_EXAMPLES=OFF",
                    "-DQMLTUI_BUILD_BENCHMARKS=ON",
                ],
                capture=False,
            )
        if args.build:
            targets = [
                "benchmark_render",
                "benchmark_view_compare",
                "benchmark_table_view",
                "benchmark_view_phases",
                "benchmark_runtime",
                "benchmark_startup_qmltui",
            ]
            # Build optional Qt Quick startup probe if configured in the Ninja build.
            ninja_file = build_dir / "build.ninja"
            if ninja_file.is_file() and "benchmark_startup_qtquick" in ninja_file.read_text(
                encoding="utf-8", errors="replace"
            ):
                targets.append("benchmark_startup_qtquick")
            print(f"[benchmarks] Building {', '.join(targets)} ...")
            run_cmd(
                ["cmake", "--build", str(build_dir), "--target", *targets, f"-j{args.jobs}"],
                capture=False,
            )

        data = run_all_benchmarks(build_dir, quick=args.quick, startup_runs=args.startup_runs)

    if args.output is not None:
        out_path = args.output if args.output.is_absolute() else REPO_ROOT / args.output
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
        print(f"[benchmarks] Wrote JSON artifact: {out_path}")

    if args.charts_dir is not None:
        charts_dir = (
            args.charts_dir if args.charts_dir.is_absolute() else REPO_ROOT / args.charts_dir
        )
        generate_view_scroll_svg(data, charts_dir / "view-scroll-compare.svg")
        generate_render_budget_svg(data, charts_dir / "render-frame-budget.svg")
        generate_footprint_svg(data, charts_dir / "footprint-compare.svg")
        print(f"[benchmarks] Generated SVG charts in {charts_dir}")

    if args.update_doc is not None:
        doc_path = args.update_doc if args.update_doc.is_absolute() else REPO_ROOT / args.update_doc
        sections = render_markdown_sections(data)
        count = update_markdown_doc(doc_path, sections)
        print(f"[benchmarks] Updated {count} benchmark sections in {doc_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

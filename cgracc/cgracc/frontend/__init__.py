"""编译器前端：源码 → 可静态化判定（M1）与后续的 IR 生成。"""
from .pystatic import ModuleReport, analyze_file, format_report

__all__ = ["ModuleReport", "analyze_file", "format_report"]

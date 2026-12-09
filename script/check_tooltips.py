#!/usr/bin/env python3
"""Audit .ui files for icon-only QToolButton/QPushButton widgets missing a toolTip."""
import pathlib
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent


def check_ui_files() -> list[str]:
    missing: list[str] = []
    for ui_path in sorted(ROOT.rglob("*.ui")):
        try:
            tree = ET.parse(ui_path)
        except ET.ParseError:
            continue
        for widget in tree.findall(".//widget"):
            cls = widget.get("class", "")
            if cls not in ("QToolButton", "QPushButton"):
                continue
            name = widget.get("name", "<unnamed>")
            props = {p.get("name"): p for p in widget.findall("property")}
            has_icon = "icon" in props or "iconSet" in props
            text_el = props.get("text")
            text_val = "".join(text_el.itertext()).strip() if text_el is not None else ""
            tip_el = props.get("toolTip")
            tip_val = "".join(tip_el.itertext()).strip() if tip_el is not None else ""
            if has_icon and not text_val and not tip_val:
                missing.append(f"{ui_path.relative_to(ROOT)}: {cls} '{name}' has icon without text or toolTip")
    return missing


def main() -> int:
    missing = check_ui_files()
    if missing:
        for item in missing:
            print(item, file=sys.stderr)
        print(f"Found {len(missing)} icon-only widgets missing toolTip.", file=sys.stderr)
        return 1
    print("check_tooltips.py: OK (0 icon-only widgets missing toolTip)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

import argparse
import re
from itertools import chain
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "Dillen-Game"
UI = GAME / "presentation/interface"
TFH = ROOT / "hoi3/tfh/interface"
TOKEN = re.compile(r'"[^"]*"|\#[^\n]*|[^\s\x7b\x7d=\#"]+|[{}=]')
PAGES = ("country_politics", "country_espionage")


def parse(path, encoding="latin1"):
    tokens = [token for token in TOKEN.findall(path.read_text(encoding=encoding, errors="replace")) if not token.startswith("#")]

    def block(index):
        fields = []
        while index < len(tokens) and tokens[index] != "}":
            if index + 1 == len(tokens) or tokens[index + 1] != "=":
                index += 1
                continue
            key = tokens[index].lower()
            index += 2
            if tokens[index] == "{":
                value, index = block(index + 1)
            else:
                value = tokens[index].strip('"')
                index += 1
            fields.append((key, value))
        return fields, index + 1

    return block(0)[0]


def blocks(fields):
    for key, value in fields:
        if isinstance(value, list):
            yield key, value
            yield from blocks(value)


def resolve(relative):
    path = GAME / "presentation" / relative.replace("\\", "/")
    compressed = path.with_suffix(".dds")
    if not path.is_file() and path.suffix.lower() == ".tga" and compressed.is_file():
        return compressed
    return path


def gui_art():
    sprites = {}
    for declaration in UI.glob("*.dasset"):
        source = dict(dict(parse(declaration))["presentation_asset"]).get("asset", "")
        if not source.endswith(".gfx"):
            continue
        for kind, fields in blocks(parse(UI / source)):
            item = dict(fields)
            if "name" in item:
                sprites[item["name"]] = (kind, item)
    windows = {}
    references = set()
    for page in PAGES:
        for suffix in (".gui", ".gfx"):
            source = page + suffix
            assert (TFH / source).read_bytes().replace(b"\r\n", b"\n") == (UI / source).read_bytes().replace(b"\r\n", b"\n"), source
        gui = dict(parse(UI / (page + ".gui")))["guitypes"]
        for kind, fields in gui:
            if kind == "windowtype":
                windows[dict(fields)["name"]] = fields
        for _, fields in blocks(gui):
            item = dict(fields)
            references.update(item[key] for key in ("spritetype", "quadtexturesprite") if item.get(key))
    interpreter = (ROOT / "Project-Dillen/lib/presentation/gui/gui_interpreter.cpp").read_text(encoding="utf8")
    bind = interpreter.split("const auto bind = [&](WidgetDefinition& target", 1)[1].split("else return false;", 1)[0]
    allowed = set(re.findall(r'key == "([a-z]+)"', bind))
    count = 0
    for kind, fields in dict(parse(UI / "government_panels.gui"))["guibindings"]:
        assert kind == "windowbinding"
        window = windows[dict(fields)["name"]]
        for entry, properties in fields:
            if entry != "widgetbinding":
                continue
            binding = dict(properties)
            assert set(binding) <= allowed, (binding["name"], set(binding) - allowed)
            subtree = window
            for name in binding.get("path", binding["name"]).split("/"):
                candidates = subtree if "path" in binding else blocks(subtree)
                matches = [(node_kind, node) for node_kind, node in candidates if isinstance(node, list) and dict(node).get("name") == name]
                assert len(matches) == 1, (dict(fields)["name"], binding)
                widget_kind, subtree = matches[0]
            if "framesource" in binding:
                assert widget_kind in ("guibuttontype", "icontype") and binding["framesource"], binding
            count += 1
    assert sprites["GFX_political_popularity_chart"][1]["size"] == "50"
    assert sprites["GFX_political_popularity_chart_small"][1]["size"] == "60"
    for name, frames in (("GFX_icon_factions", 3), ("GFX_intel_tab_ministers", 2), ("GFX_intel_tab_production", 2),
                         ("GFX_autosend_priorities_big", 4), ("GFX_autosend_priorities_small", 4), ("GFX_spy_bar", 11)):
        assert int(sprites[name][1]["noofframes"]) == frames, name
    resources = set()
    for name in references | {"GFX_sort_comintern", "GFX_sort_allies", "GFX_sort_axis", "GFX_button_filter_continent"}:
        _, sprite = sprites[name]
        resources.update(resolve(sprite[key]) for key in ("texturefile", "texturefile1", "texturefile2", "effectfile") if sprite.get(key))
    print(f"TFH originals: 4/4; native GUI sprite references: {len(references)}; verified widget binding paths: {count}")
    return resources


def country_art():
    flags = set()
    picture_by_id = {}
    for tag, country_file in parse(GAME / "common/countries.txt", "gbk"):
        if not re.fullmatch(r"[a-z0-9]{3}", tag) or not isinstance(country_file, str):
            continue
        flags.add(resolve(f"gfx/flags/{tag.upper()}.tga"))
        for key, ministers in parse(GAME / "common" / country_file, "gbk"):
            if key != "ministers" or not isinstance(ministers, list):
                continue
            for identity, fields in ministers:
                if identity.isdecimal() and isinstance(fields, list):
                    picture_by_id[int(identity)] = dict(fields).get("picture", "")
    portraits = {resolve(f"gfx/pictures/portraits/{name}.tga") for name in picture_by_id.values()
                 if name and name not in ("empty_position", "empty_minister_position")}
    return flags, portraits


def main():
    parser = argparse.ArgumentParser(description="Read-only native government art audit; no build or game process.")
    parser.add_argument("--missing", action="store_true", help="print every missing genuine local path across registered definitions")
    parser.add_argument("--decode", action="store_true", help="also decode present images with Pillow (including JPEG portraits named .tga)")
    options = parser.parse_args()
    native = gui_art()
    flags, portraits = country_art()
    gaps = set()
    for name, files in (("Native GFX files", native), ("Registered flags", flags), ("Named minister portraits", portraits)):
        missing = {file for file in files if not file.is_file()}
        gaps.update(missing)
        print(f"{name}: {len(files) - len(missing)}/{len(files)} present; {len(missing)} missing")
    if options.decode:
        from PIL import Image
        decoded = 0
        for file in chain(native, flags, portraits):
            if file in gaps or file.suffix.lower() not in (".dds", ".tga"):
                continue
            with Image.open(file) as picture:
                picture.load()
            decoded += 1
        print(f"Decoded {decoded} existing image files")
    if options.missing:
        for file in sorted(gaps):
            print(file.relative_to(GAME / "presentation").as_posix())
    return int(any(not file.is_file() for file in native))


if __name__ == "__main__":
    raise SystemExit(main())

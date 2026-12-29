"""Read-only native GUI declaration audit. See Project-Dillen原生GUI接线核查.md for limits."""
import argparse
import hashlib
import re
import struct
from collections import Counter, defaultdict, deque
from copy import copy
from itertools import chain
from pathlib import Path


GAME = Path(__file__).resolve().parents[2] / "Dillen-Game"
VERSION = "2.3"
SESSION = Path("assembly/game.dsession")
TOKEN = re.compile(r'#[^\n]*|"(?:\\.|[^"\\])*"|[{}=]|[^\s{}="#;]+|"')
WINDOW = {"windowtype", "eu3dialogtype"}
BUTTON = {"guibuttontype", "checkboxtype"}
WIDGET = WINDOW | BUTTON | set("""
icontype shieldtype textboxtype instanttextboxtype editboxtype overlappingelementsboxtype
listboxtype progressbartype scrollbartype colorboxtype indexedmaptype markerlayertype customwidgettype
""".split())
SPRITE = set("""
spritetype textspritetype tilespritetype corneredtilespritetype maskedshieldtype
progressbartype indexedmapresourcetype piecharttype linecharttype
""".split())
EVENT = set("""
onclick onpress onrelease onrightclick ondragstart ondrag ondragend markeraction selectedaction
""".split())
DATA = set("""
datasource spritesource texturesource spritebinding framesource framebinding textsource
textbinding textvalue valuesource valuebinding progresssource tooltipsource tooltipbinding
tooltipvalue dragvaluesource tintsource rotationsource pressedspritesource
""".split())
FLAGS = {"visiblewhen", "enabledwhen", "visible", "enabled", "itemtemplate", "template",
         "spritesizing", "spritevalueprefix", "spriteprefix", "slotname"}
FALSE = {"false", "no", "0"}
WEATHER = {"day_night", "weather_icon", "temperature_txt", "wind_icon", "wind_status",
           "ground_status_icon"}
VIEWS = ("files", "windows", "widgets", "edges", "sprites", "actions", "data",
         "issues", "buildings", "weather", "groups", "providers", "coverage", "branches",
         "graphics", "orders", "maps", "picks", "pictures", "routes", "manifest",
         "focus", "layers", "uses", "mirrors", "overlaps", "event_images", "choices", "tips")


class Block:
    def __init__(self, tag, location):
        self.tag = tag.lower()
        self.loc = location
        self.fields = {}
        self.repeated = defaultdict(list)
        self.children = []

    def get(self, key, default=""):
        return self.fields.get(key, default)

    @property
    def name(self):
        return self.get("name")

    def blocks(self, tag):
        return [child for child in self.children if child.tag == tag]

    def walk(self):
        yield self
        for child in self.children:
            yield from child.walk()


def parse(path, raw):
    try:
        source = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        source = raw.decode("latin1")
    root = Block("", str(path))
    stack = [root]
    previous = key = None
    line = 1
    offset = 0
    for match in TOKEN.finditer(source):
        line += source.count("\n", offset, match.start())
        offset = match.start()
        token = match.group()
        if token.startswith("#"):
            continue
        if token == '"':
            raise ValueError(f"{path}:{line}: unmatched quote")
        if token == "=":
            key = previous
            previous = None
        elif token in ("{", "}"):
            if token == "{":
                child = Block(key or "", f"{path}:{key_line if key else line}")
                stack[-1].children.append(child)
                stack.append(child)
            elif len(stack) == 1:
                raise ValueError(f"{path}:{line}: unexpected closing brace")
            else:
                stack.pop()
            previous = key = None
        else:
            value = token[1:-1] if token.startswith('"') else token
            if key is not None:
                field = key.lower()
                stack[-1].fields[field] = value
                if field in {"include", "exclude", "asset", "texturefile", "interaction", "item", "step"}:
                    stack[-1].repeated[field].append(value)
                key = None
            else:
                previous = value
                key_line = line
    if len(stack) != 1:
        raise ValueError(f"{stack[-1].loc}: unclosed block")
    return root


def pattern(glob):
    parts = re.split(r"(\*\*/|\*|\?)", glob)
    wild = {"**/": "(?:.*/)?", "*": "[^/]*", "?": "[^/]"}
    return re.compile("".join(wild.get(part, re.escape(part)) for part in parts))


def session_assets(files, raw):
    session, = parse(SESSION.as_posix(), raw).blocks("session")
    selected = defaultdict(list)
    for layer in session.blocks("source"):
        base = (GAME / SESSION.parent / layer.get("path")).resolve().relative_to(GAME)
        includes = list(map(pattern, layer.repeated["include"]))
        excludes = list(map(pattern, layer.repeated["exclude"]))
        for path in files:
            if path.suffix != ".dasset" or base not in path.parents:
                continue
            relative = path.relative_to(base).as_posix()
            if includes and not any(rule.fullmatch(relative) for rule in includes):
                continue
            if not any(rule.fullmatch(relative) for rule in excludes):
                selected[path].append(layer.loc)
    return selected


def attributes(node, keys):
    return " ".join(f"{key}={value}" for key, value in node.fields.items()
                    if key in keys and value)


def off(node, prefix):
    return any(node.get(key).lower() in FALSE for key in (prefix, prefix + "when"))


def sprite_keys(node):
    primary = node.get("spritetype") or node.get("quadtexturesprite")
    if not primary and node.tag == "listboxtype":
        primary = node.get("background")
    return [value for value in (primary, node.get("pressedtexturesprite") or
            node.get("pressedquadtexturesprite"), node.get("bordersprite") or
            node.get("framesprite") or node.get("windowframe"), node.get("tooltipsprite"),
            node.get("markeractionsprite")) if value]


class Audit:
    def __init__(self):
        self.rows = defaultdict(list)
        self.counts = defaultdict(Counter)
        self.sources = defaultdict(list)
        self.assets = {}
        self.producers = defaultdict(list)
        self.actions = defaultdict(list)
        self.roots = defaultdict(list)
        self.templates = defaultdict(list)
        self.sprites = defaultdict(list)
        self.origins = {}
        self.copies = {}
        self.buildings = defaultdict(list)
        self.interaction_prefixes = set()
        self.bound = defaultdict(list)
        self.parents = {}
        self.paths = {}
        self.variants = {}
        self.physical = {}
        self.loaded = set()
        self.reached = {}
        self.texture_root = GAME / "presentation"
        self.hashes = {}
        self.graphics = defaultdict(list)
        self.file_counts = defaultdict(Counter)
        self.static_uses = Counter()
        self.queries = {}
        self.properties = {}
        self.gui_payloads = set()
        self.focus_counts = defaultdict(Counter)
        self.image_candidates = []
        self.choice_paths = defaultdict(set)
        self.registry = defaultdict(list)
        self.repeat_lists = defaultdict(list)

    def read(self, path):
        raw = (GAME / path).read_bytes()
        self.hashes[path.as_posix()] = hashlib.sha256(raw).hexdigest()
        return raw

    def record(self, view, *values):
        self.rows[view].append("\t".join(str(value).replace("\n", "\\n").replace("\t", " ")
                                         for value in values if value != ""))

    def catalog(self, files):
        selected = session_assets(files, self.read(SESSION))
        groups = []
        self.counts["dasset"]["all"] = sum(path.suffix == ".dasset" for path in files)
        self.counts["dasset"]["selected"] = len(selected)
        for path in files:
            if path.suffix != ".dasset":
                continue
            raw = self.read(path)
            if path not in selected and b"gui_source" not in raw:
                continue
            for asset in parse(path.as_posix(), raw).blocks("presentation_asset"):
                kind = asset.get("kind")
                if kind == "gui_source":
                    payload = (GAME / path.parent / asset.get("asset")).resolve().relative_to(GAME)
                    properties, = asset.blocks("properties")
                    order = int(properties.get("load_order", "0"))
                    self.sources[payload].append((order, asset.name, asset, selected.get(path)))
                    if path in selected:
                        self.loaded.add(payload)
                        if properties.get("format") != "clausewitz_gui_v1":
                            self.record("issues", "gui-format?", payload, asset.loc)
                        elif payload.suffix.lower() not in {".gfx", ".sgfx"}:
                            self.gui_payloads.add(payload)
                if path not in selected:
                    continue
                self.assets[asset.name] = asset.loc
                if path.name == "desktop_map.dasset":
                    for props in asset.blocks("properties"):
                        self.properties.update(props.fields)
                if kind == "gui_interaction_binding":
                    for props in asset.blocks("properties"):
                        if props.get("data_prefix"):
                            self.interaction_prefixes.add(props.get("data_prefix") + ".fields.")
                        if props.get("choice_action"):
                            self.actions[props.get("choice_action")].append(props)
                            for key, value in props.fields.items():
                                if key.startswith(("row_field.", "row_number.", "row_flag.")):
                                    self.choice_paths[props.get("window")].add(value)
                        for key in ("choice_source", "list"):
                            if props.get(key):
                                self.producers[props.get(key)].append(props)
                for content in asset.blocks("content"):
                    for node in content.children:
                        if node.tag == "resource" and node.name == "event.image":
                            self.image_candidates.extend(node.blocks("candidate"))
                        if kind == "desktop_view" and node.tag == "window":
                            self.roots[node.name].append(node)
                        if kind == "gui_action_binding" and node.tag == "action":
                            self.actions[node.name].append(node)
                            for param in node.blocks("parameter"):
                                if param.name == "target" and param.get("value"):
                                    self.producers[param.get("value")].append(param)
                                elif param.name.startswith("set."):
                                    self.producers[param.name[4:]].append(param)
                        if node.tag in {"text", "join", "format", "view", "resource", "projection"}:
                            self.producers[node.name or node.get("query")].append(node)
                        if node.tag == "projection" and not node.get("rows"):
                            for field in node.blocks("field"):
                                self.producers[node.get("query") + "." + field.name].append(field)
                        if kind == "native_province_panel" and node.tag == "hidden" and node.get("path") in WEATHER:
                            self.record("weather", "panel-hidden", node.get("path"), node.loc)
                for queries in asset.blocks("queries"):
                    for query in queries.blocks("query"):
                        self.queries[query.name] = query
                        self.producers[query.name].append(query)
                        if query.name == "assembly.province.building_rows":
                            self.building_rows(query)
                        if query.name in {"map.modes.weather", "map.weather.layers", "map.weather.reading", "map.weather.heading"}:
                            for field in query.walk():
                                if field.get("component") or field.tag in {"context_input", "object_get"}:
                                    self.record("weather", query.name, field.loc, field.tag,
                                                field.get("component"), field.name, field.get("key"))
                if kind == "desktop_view":
                    properties, = asset.blocks("properties")
                    for target in ("console_output_list", "journal_target"):
                        if properties.get(target):
                            self.producers[properties.get(target)].append(properties)
                    self.texture_root = (GAME / SESSION.parent / properties.get("content_root")
                                         / properties.get("gui_asset_root")).resolve()
                    content, = asset.blocks("content")
                    groups.extend(content.blocks("group"))
        for group in groups:
            for name in group.repeated["asset"] + group.repeated["interaction"]:
                self.record("groups", name, self.assets.get(name, "check"), group.loc, group.get("when"))
                if name not in self.assets:
                    self.record("issues", "group-asset?", name, group.loc)

    def layout(self, node, path, parent=None, variant=""):
        if node.tag == "spritetypes":
            return
        if node.tag == "bg_event_temp":
            variant = node.name or node.get("visible")
        if node.tag in WIDGET:
            self.paths[node] = (self.paths[parent] + "/" if parent else "") + (node.name or "<anonymous>")
            self.parents[node] = parent
            self.variants[node] = variant
            self.physical[node] = path
            if path in self.loaded and node.name and (parent is None or node.tag in WINDOW):
                self.templates[node.name].append(node)
            parent = node
        for child in node.children:
            if parent is None or child.tag in WIDGET:
                self.layout(child, path, parent, variant)

    def clone(self, original, parent, rule, kind):
        node = copy(original)
        node.children = []
        node.fields = original.fields.copy()
        self.origins[node] = self.origins.get(original, original)
        self.parents[node] = parent
        self.variants[node] = self.variants[original]
        self.bound[node] = self.bound[original].copy()
        if original in self.copies:
            self.copies[node] = self.copies[original]
        if kind == "layoutFrom":
            node.fields["name"] = rule.name
        elif kind == "repeatbinding":
            node.fields.update({key: value for key, value in rule.fields.items()
                                if key not in {"name", "template"}})
        if kind:
            self.bound[node].append(rule.loc)
            self.copies[node] = kind
        if parent:
            parent.children.append(node)
        self.paths[node] = (self.paths[parent] + "/" if parent else "") + node.name
        for child in original.children:
            if child in self.paths:
                self.clone(child, node, rule, "")
        return node

    def bind(self, declaration):
        name = declaration.name
        original = declaration.get("layoutfrom")
        if original:
            prototypes = list(self.templates.get(original, []))
            if not prototypes or name in self.templates:
                self.record("issues", "layoutFrom?", name, original, declaration.loc)
                return
            for prototype in prototypes:
                clone = self.clone(prototype, None, declaration, "layoutFrom")
                self.templates[name].append(clone)
                self.record("edges", "layoutFrom", name, original, declaration.loc, prototype.loc)
        windows = [node for node in self.templates.get(name, []) if node.tag in WINDOW]
        if not windows:
            self.record("issues", "binding-window?", name, declaration.loc)
        for window in windows:
            if "visiblewhen" in declaration.fields:
                window.fields["visiblewhen"] = declaration.get("visiblewhen")
                self.bound[window].append(declaration.loc)
            index = defaultdict(list)
            for child in window.walk():
                if child in self.paths:
                    index[child.name].append(child)
            for slot in self.repeat_lists[window]:
                index[slot.name].append(slot)
            for rule in declaration.children:
                if rule.tag in ("repeatbinding", "mountbinding"):
                    reference = rule.get("template")
                    candidates = self.templates.get(reference, [])
                    variants = [node for node in candidates if self.variants[node] == self.variants[window]]
                    targets = variants or [node for node in candidates if not self.variants[node]]
                    if len(targets) != 1 or targets[0] is window:
                        self.record("issues", "prototype?", name, reference, rule.loc)
                        continue
                    if rule.tag == "mountbinding":
                        anchors = index[rule.name]
                        if len(anchors) != 1:
                            self.record("issues", "mount-anchor?", name, rule.name, rule.loc)
                            continue
                        if anchors[0].tag == "icontype":
                            anchors[0].fields["visible"] = "no"
                            self.bound[anchors[0]].append(rule.loc)
                    elif index[rule.name]:
                        self.record("issues", "repeat-name?", name, rule.name, rule.loc)
                        continue
                    instance = self.clone(targets[0], window, rule, rule.tag)
                    if rule.tag == "repeatbinding":
                        slot = Block("listboxtype", rule.loc)
                        slot.fields.update(name=rule.name, itemtemplate=instance.name,
                                           datasource=instance.get("datasource"))
                        self.repeat_lists[window].append(slot)
                        self.parents[slot] = window
                        self.paths[slot] = self.paths[window] + "/" + slot.name
                        index[slot.name].append(slot)
                    for child in instance.walk():
                        index[child.name].append(child)
                    self.record("edges", rule.tag, name, self.variants[window], reference,
                                rule.name, rule.loc, attributes(rule, DATA | EVENT), targets[0].loc)
                    continue
                targets = index[rule.name]
                if rule.get("path"):
                    full = self.paths[window] + "/" + rule.get("path")
                    targets = [target for target in targets if self.paths[target] == full]
                if len(targets) != 1 or rule.tag != "widgetbinding":
                    self.record("issues", "binding-target?", name, rule.name,
                                rule.get("path"), len(targets), rule.loc)
                    continue
                target, = targets
                slot = rule.get("slotname")
                if slot and (target.tag != "listboxtype" or index[slot]):
                    self.record("issues", "slot-name?", name, rule.name, slot, rule.loc)
                    continue
                target.fields.update(rule.fields)
                self.bound[target].append(rule.loc)
                if slot:
                    index[rule.name].remove(target)
                    index[slot].append(target)
                    target.fields["name"] = slot
                    for child in target.walk():
                        if child in self.paths:
                            self.paths[child] = self.paths[self.parents[child]] + "/" + child.name

    def payload(self, path, raw):
        document = parse(path.as_posix(), raw)
        counts = self.file_counts[path]
        if path.suffix.lower() in (".gui", ".sgui") or path in self.gui_payloads:
            self.layout(document, path)
            counts["bindings"] = sum(node.tag in {"widgetbinding", "repeatbinding", "mountbinding"}
                                     for node in document.walk())
            counts["positions"] = sum(node.tag == "positiontype" for node in document.walk())
            if path in self.loaded:
                for data in document.blocks("guidata"):
                    for node in data.children:
                        if node.name:
                            self.producers[node.name].append(node)
                for bindings in document.blocks("guibindings"):
                    for rule in bindings.blocks("windowbinding"):
                        self.bind(rule)
        for node in document.walk():
            if path.suffix in (".gfx", ".sgfx") and node.name:
                status = "selected" if path in self.loaded else "outside"
                textures = self.textures(node)
                self.graphics[node.tag, node.name].append((node, path))
                counts["named"] += 1
                counts["missing"] += sum(value.startswith("missing:") for value in textures)
                self.counts["gfx-named"][status] += 1
                self.record("graphics", status, node.tag, node.name, node.loc, *textures)
            if node.tag in SPRITE and node.name and node not in self.paths:
                self.sprites[node.name].append((node, path))
                counts["sprite"] += 1
            elif node.tag == "weatherbillboardtype":
                self.counts["weather-billboards"]["selected" if path in self.loaded else "outside"] += 1
                self.record("weather", node.tag, node.name, node.loc, path in self.loaded,
                            *[self.texture(value) for value in node.repeated["texturefile"]])

    def texture(self, value):
        normalized = value.replace("\\", "/")
        path = self.texture_root / normalized
        if not path.is_file() and path.suffix.lower() == ".tga" and path.with_suffix(".dds").is_file():
            path = path.with_suffix(".dds")
        if not path.is_file() and not normalized.startswith("gfx/"):
            path = self.texture_root / "gfx" / normalized
        return ("ok:" if path.is_file() else "missing:") + path.relative_to(self.texture_root).as_posix()

    def textures(self, node):
        return [self.texture(value) for value in node.repeated["texturefile"] +
                [node.get("texturefile1"), node.get("texturefile2")] if value]

    def sprite_status(self, name):
        matches = self.sprites.get(name, [])
        active = [node for node, path in matches if path in self.loaded]
        if not active:
            return "outside" if matches else "unknown"
        if len(active) > 1:
            return "multiple"
        if active[0].tag in ("piecharttype", "linecharttype"):
            return "chart"
        textures = self.textures(active[0])
        if not textures and active[0].tag == "progressbartype":
            return "colour-bar"
        if any(value.startswith("missing:") for value in textures):
            return "path?"
        return "present" if textures else "no-file"

    def trace(self):
        todo = deque()
        for name, declarations in self.roots.items():
            targets = self.templates.get(name, [])
            if not targets:
                self.record("issues", "desktop-root?", name, declarations[0].loc)
            for target in targets:
                todo.append((target, "desktop"))
            for rule in declarations:
                self.record("edges", "desktop", name, rule.loc, rule.get("when"))
        while todo:
            node, role = todo.popleft()
            if node in self.reached:
                continue
            self.reached[node] = role
            todo.extend((child, self.copies.get(child, "child")) for child in node.children
                        if child in self.paths)
            name = node.get("itemtemplate") or node.get("template")
            if name:
                targets = self.templates.get(name, [])
                self.record("edges", "list", self.paths[node], self.variants[node], name, node.loc,
                            attributes(node, DATA | EVENT), *self.bound[node],
                            ",".join(target.loc for target in targets) or "local?")
                if not targets:
                    self.record("issues", "template-or-local?", self.paths[node], name, node.loc)
                todo.extend((target, "list") for target in targets)

    def building_rows(self, query):
        for node in query.walk():
            if node.tag == "item":
                for obj in node.blocks("object"):
                    values = {field.name: field.get("value") for field in obj.blocks("field")}
                    if "key" in values and "column" in values:
                        self.buildings[values["key"]].append((node.loc, values))
        for expression in query.blocks("expression"):
            for obj in expression.blocks("object"):
                for field in obj.blocks("field"):
                    self.record("buildings", "output", field.name, field.loc)

    def check_buildings(self):
        path = Path("common/buildings.txt")
        definitions = parse(path.as_posix(), self.read(path)).children
        commands = Path("assembly/production/production_site_commands.txt")
        orders = {node.get("id"): node.loc for node in parse(
            commands.as_posix(), self.read(commands)).blocks("site_order")}
        order = 0
        for index, definition in enumerate(definitions):
            key = definition.tag
            if definition.get("show_for_province").lower() in FALSE:
                self.record("buildings", "excluded", key, definition.loc)
                continue
            column = "buildings_left" if index < len(definitions) // 2 else "buildings_right"
            sprite = "GFX_provinceview_" + key
            matches = self.buildings.pop(key, [])
            expected = (column, str(order), sprite)
            actual = [(row.get("column"), row.get("order"), row.get("sprite")) for loc, row in matches]
            status = "match" if actual == [expected] else "check"
            self.counts["building-layout"][status] += 1
            if status == "check":
                self.record("issues", "building-layout?", key, expected, actual)
            action = "province.construct." + key
            cases = [case.loc for route in self.actions.get("province.construct.route", [])
                     if route.get("list") == column for case in route.walk()
                     if case.tag == "case" and case.get("step") == action]
            programs = [node.loc + ":" + node.get("program") for node in self.actions.get(action, [])
                        if node.get("program") == "dillen.assembly.production_site::" + key]
            state = self.sprite_status(sprite)
            self.counts["building-sprites"][state] += 1
            if not cases or not programs or state != "present" or key not in orders:
                self.record("issues", "building-chain?", key, state, cases, programs)
            self.record("buildings", status, key, definition.loc, *expected, state,
                        *[loc for loc, row in matches], *cases, *programs, orders.get(key, "no-order"))
            for resource, path in self.sprites.get(sprite, []):
                if path in self.loaded:
                    for texture in self.textures(resource):
                        if texture.startswith("ok:") and texture.lower().endswith(".dds"):
                            with (self.texture_root / texture[3:]).open("rb") as stream:
                                header = stream.read(20)
                            size = "check"
                            if len(header) == 20 and header.startswith(b"DDS "):
                                height, width = struct.unpack_from("<II", header, 12)
                                size = f"{width}x{height}"
                            self.counts["building-dds"][size] += 1
                            self.record("buildings", "dds", key, resource.loc, texture, size)
            order += 1
        for key in self.buildings:
            self.record("issues", "extra-building-row?", key, self.buildings[key])

    def choice_slots(self, row):
        window = self.parents[row]
        for slot in chain(self.repeat_lists[window], window.walk()):
            if slot.tag != "listboxtype" or slot.get("itemtemplate") != row.name:
                continue
            ancestor = slot
            while ancestor and not off(ancestor, "visible"):
                ancestor = self.parents[ancestor]
            if not ancestor:
                yield slot

    def bindings(self, node, source):
        for key, value in node.fields.items():
            if not value:
                continue
            if key in EVENT:
                matches = self.actions.get(value, [])
                status = "declared" if matches else "check"
                self.counts["event-fields"][status] += 1
                if not matches:
                    self.record("issues", "action?", value, key, source, node.loc, *self.bound[node])
                self.record("actions", status, value, key, source, node.loc, *self.bound[node],
                            *[action.loc + ":" + action.get("list") for action in matches])
                if self.copies.get(node) == "repeatbinding" and any(action.get("choice_action") for action in matches):
                    window = source.split("/")[0]
                    slots = list(self.choice_slots(node))
                    slot = slots[0] if len(slots) == 1 else None
                    route = (window, slot.name if slot else "-", slot.get("datasource") if slot else "-", value)
                    candidates = [action for action in matches if route == tuple(action.get(field) for field in
                                  ("window", "choice_list", "choice_source", "choice_action"))]
                    if len(slots) > 1 or len(candidates) > 1:
                        result = "ambiguous"
                    elif slot and candidates:
                        result = "unique"
                    else:
                        result = "absent"
                    consumers = [self.paths[item] + "@" + item.loc for item in slots]
                    if result != "unique":
                        self.record("issues", "choice-route?", result, *route, self.variants[node], node.loc, *consumers)
                    self.counts["choice-routes"][result] += 1
                    self.record("choices", result, *route, self.variants[node], node.loc, *self.bound[node],
                                *[action.loc + ":" + action.get("subject_type") for action in candidates], *consumers)
            if key in DATA:
                matches = self.producers.get(value, [])
                dynamic = value.startswith("item.") or "{" in value or any(
                    value.startswith(prefix) for prefix in self.interaction_prefixes)
                status = "dynamic" if dynamic else "named" if matches else "check"
                if status == "check" and value.isascii():
                    matches = self.registry.get(value.strip().lower(), [])
                    if matches:
                        status = "normalized"
                self.counts["data-fields"][status] += 1
                self.record("data", status, value, key, source, node.loc, *self.bound[node],
                            *[field.loc + ":" + field.tag for field in matches[:4]],
                            f"+{len(matches) - 4}" if len(matches) > 4 else "")

    def focus(self, node, path, source, visibility, disabled, direct, data, line):
        root = source.split("/")[0]
        if path.name == "orders.gui":
            family = "orders-original"
        elif root in {"land_unit_order", "air_unit_order", "naval_unit_order", "order_entry",
                      "air_order_entry", "air_order_date"}:
            family = "orders"
        elif path.name == "combat.gui":
            family = "combat"
        elif path.name == "battleplansinterface.gui" or node.name.startswith("menubar_plans_"):
            family = "plans"
        elif path.name == "country_theatres.gui" or root in {"country_theatres", "theatre_oob_entry"}:
            family = "theatres"
        elif path.name == "stratwarfaremanager.gui":
            family = "war-statistics"
        elif root in {"EventWindow", "Event_Province_Window"}:
            family = root
        elif root in {"DecisionPreview", "diplomatic_decision_entry"} or node.name == "decisions_listbox":
            family = "decisions"
        elif node.get("onclick") == "map.set_mode.weather" or (root == "province_view" and node.name in WEATHER):
            family = "weather"
        elif root == "building_member" or source.startswith("province_view/buildings_"):
            family = "buildings"
        elif path.name == "province_interface.gui":
            family = "province-rest"
        else:
            return
        if node not in self.reached:
            state = line[0]
        elif visibility in {"off", "ancestor-off"}:
            state = visibility
        elif disabled:
            state = "disabled"
        elif direct:
            state = "event" if all(self.actions.get(node.get(key)) for key in EVENT if node.get(key)) else "event?"
        elif node.get("datasource"):
            state = "source"
        elif node.tag in BUTTON:
            state = "button?"
        else:
            state = "data" if data else "other"
        self.focus_counts[family][state] += 1
        self.record("focus", family, state, *line)

    def widgets(self):
        for key, providers in self.producers.items():
            if key.isascii():
                self.registry[key.strip().lower()].extend(providers)
        traced = {self.origins.get(node, node) for node in self.reached}
        active = defaultdict(list)
        for node in self.reached:
            active[self.paths[node], node.tag].append(node)
        per_file = defaultdict(Counter)
        for node, path in self.physical.items():
            status = "reached" if node in traced else "untraced" if path in self.loaded else "outside"
            self.counts["nodes"][status] += 1
            per_file[path.as_posix()][status] += 1
            self.file_counts[path][status] += 1
            if status == "outside":
                matches = active[self.paths[node], node.tag]
                result = "unique" if len(matches) == 1 else "ambiguous" if matches else "absent"
                self.counts["outside-path-type"][result] += 1
                self.record("overlaps", result, self.paths[node], node.tag, node.loc,
                            *[candidate.loc for candidate in matches])
            if node not in traced and (not self.parents[node] or self.parents[node] in traced):
                self.record("branches", status, path.as_posix(), self.paths[node], node.loc)
            self.counts["nodes " + path.parts[0]][status] += 1
            if path.parent == Path("presentation/interface") and path.suffix == ".gui":
                self.counts["nodes interface.gui"][status] += 1
        for index, row in enumerate(self.rows["files"]):
            counts = per_file[row.split("\t")[1]]
            if counts:
                self.rows["files"][index] += "\t" + " ".join(
                    f"{key}={value}" for key, value in sorted(counts.items()))
        contexts = list(self.reached) + [node for node in self.physical if node not in traced]
        for node in contexts:
            path = self.physical[self.origins.get(node, node)]
            source = self.paths[node]
            role = self.reached.get(node, "untraced" if path in self.loaded else "outside")
            if node.tag in WINDOW or not self.parents[node] or node in self.copies:
                self.record("windows", role, source, self.variants[node], node.tag, node.loc,
                            attributes(node, FLAGS), *self.bound[node])
                self.counts["windows+free-templates"][role] += 1
            parent = self.parents[node]
            hidden = off(node, "visible")
            disabled = off(node, "enabled")
            inherited = False
            while parent:
                inherited |= off(parent, "visible")
                disabled |= off(parent, "enabled")
                parent = self.parents[parent]
            visibility = ("off" if hidden else "ancestor-off" if inherited else
                          "conditional" if node.get("visiblewhen") else "default")
            direct = any(node.get(key) for key in EVENT)
            data = any(node.get(key) for key in DATA)
            sprites = sprite_keys(node)
            line = (role, visibility, "disabled" if off(node, "enabled") else "",
                    source, self.variants[node], node.tag, node.loc,
                    attributes(node, EVENT | DATA | FLAGS), *self.bound[node],
                    *[name + ":" + self.sprite_status(name) for name in sprites])
            self.record("widgets", *line)
            self.focus(node, path, source, visibility, disabled, direct, data, line)
            if source.startswith("province_view/") and node.name in WEATHER:
                self.record("weather", *line)
                self.counts["province-weather"][visibility] += 1
            if node.get("onclick") == "map.set_mode.weather":
                self.record("weather", *line)
            if source.startswith("building_member/") or source.startswith("province_view/buildings_"):
                self.record("buildings", "widget", *line)
            if node not in self.reached:
                continue
            counts = self.file_counts[path]
            counts["contexts"] += 1
            counts["off"] += hidden or inherited
            counts["event"] += direct
            counts["data"] += data
            counts["bound"] += bool(self.bound[node])
            self.counts["contexts"]["reached"] += 1
            self.counts["visibility"][visibility] += 1
            for label, condition in (("binding", self.bound[node]), ("event", direct), ("data", data),
                                     ("dynamic-sprite", node.get("spritesource")),
                                     ("static-sprite", sprites), ("disabled", off(node, "enabled"))):
                if condition:
                    self.counts["reached-contexts"][label] += 1
            if node.tag in {"listboxtype", "overlappingelementsboxtype"} and node.get("datasource") and not (
                    node.get("itemtemplate") or node.get("template")):
                self.record("issues", "list-without-template?", *line)
            if node.tag in BUTTON:
                category = ("hidden" if hidden or inherited else "disabled" if off(node, "enabled")
                            else "event" if direct else "review")
                self.counts["buttons+checkboxes"][category] += 1
                if category == "review":
                    self.record("issues", "no-direct-event?", *line)
            for name in sprites:
                status = self.sprite_status(name)
                self.record("uses", name, status, visibility, source, node.loc,
                            *[resource.loc for resource, origin in self.sprites[name] if origin in self.loaded])
                self.static_uses[name] += 1
                self.counts["static-refs"][status] += 1
                if status not in {"present", "chart", "colour-bar"}:
                    self.record("issues", "sprite-" + status, name, *line)
            self.bindings(node, source)

    def routes(self):
        for name, actions in sorted(self.actions.items()):
            for action in actions:
                self.record("routes", "declaration", name, action.loc, action.tag,
                            attributes(action, {"phase", "event_source", "list", "source_widget",
                                                "host", "local", "program", "subject", "condition"}))
                for node in action.walk():
                    for target in node.repeated["step"]:
                        destinations = self.actions.get(target, [])
                        status = "candidate" if destinations else "unresolved"
                        self.counts["route-steps"][status] += 1
                        self.record("routes", status, name, target, node.loc, node.get("when"),
                                    *[destination.loc for destination in destinations])

    def check_orders(self):
        reached = defaultdict(list)
        for node in self.reached:
            reached[self.paths[node]].append(node)
        for native, path in self.physical.items():
            if path.as_posix() != "presentation/interface/orders.gui":
                continue
            source = self.paths[native]
            target = re.sub(r"/(range|angle|width)_slider/ds_", r"/\1_slider/\1_", source)
            matches = reached[target]
            status = "ambiguous" if matches else "absent"
            if len(matches) == 1:
                status = "path" if source == target else "alias"
            self.counts["order-paths"][status] += 1
            if len(matches) != 1:
                self.record("orders", status, source, native.loc, target, len(matches))
                continue
            active, = matches
            changed = []
            if active.tag != native.tag:
                changed.append("type")
            for key in ("position", "size"):
                if [part.fields for part in native.blocks(key)] != [part.fields for part in active.blocks(key)]:
                    changed.append(key)
            if sprite_keys(native) != sprite_keys(active):
                changed.append("sprite")
            self.counts["order-declarations"]["different" if changed else "matched"] += 1
            self.record("orders", status, source, native.loc, target, active.loc, ",".join(changed) or "-",
                        attributes(active, EVENT) or "-", attributes(active, DATA) or "-",
                        attributes(active, FLAGS) or "-", *self.bound[active])

    def check_map_graphic(self, layer, key, kind, name, location):
        matches = [(node, path) for node, path in self.graphics[kind.lower(), name] if path in self.loaded]
        result = "unique" if len(matches) == 1 else "ambiguous" if matches else "absent"
        self.counts["map-graphics"][result] += 1
        if not matches:
            self.record("maps", layer, key, kind or "-", name or "-", location, result)
        for node, path in matches:
            textures = self.textures(node)
            dimensions = []
            for texture in textures:
                if not texture.startswith("ok:") or not texture.lower().endswith(".dds"):
                    continue
                with (self.texture_root / texture[3:]).open("rb") as stream:
                    header = stream.read(20)
                if len(header) == 20 and header.startswith(b"DDS "):
                    height, width = struct.unpack_from("<II", header, 12)
                    dimensions.append(f"{width}x{height}")
            self.record("maps", layer, key, kind, name, location, result, node.loc,
                        node.get("scale") or "-", node.get("noofframes") or "-",
                        ",".join(dimensions) or "-", *textures)

    def check_maps(self):
        document = self.queries.get("map.building_graphics")
        mapping = {node.name: node.get("value") for node in document.walk()
                   if node.tag == "field"} if document else {}
        path = Path("common/buildings.txt")
        for definition in parse(path.as_posix(), self.read(path)).children:
            if definition.get("onmap") == "yes":
                self.check_map_graphic("building", definition.tag, self.properties.get("badge_type", ""),
                                       mapping.get(definition.tag, ""), definition.loc)
        for key, query in self.properties.items():
            if not key.startswith("mode_layers."):
                continue
            layer = key.split(".", 1)[1]
            document = self.queries.get(query)
            if not document:
                self.record("issues", "mode-query?", layer, query)
                continue
            for group in document.walk():
                if group.tag != "field" or group.name != "icons":
                    continue
                for item in group.walk():
                    if item.tag != "object":
                        continue
                    fields = {child.name: child for child in item.blocks("field")}
                    graphic = fields.get("graphic")
                    if not graphic:
                        continue
                    kind = (fields["graphic_type"].get("value") if "graphic_type" in fields
                            else self.properties.get("badge_type", ""))
                    if graphic.get("value"):
                        name = graphic.get("value")
                        self.check_map_graphic(layer, name, kind, name, graphic.loc)
                    else:
                        scopes = {part.get("scope_value") for part in graphic.walk() if part.get("scope_value")}
                        lists = [items for scope in group.walk() if scope.tag == "scope" and scope.name in scopes
                                 for collection in scope.blocks("collection") for items in collection.blocks("list")
                                 if items.repeated["item"]]
                        if len(lists) != 1:
                            self.record("issues", "dynamic-graphic?", layer, graphic.loc)
                            continue
                        for name in lists[0].repeated["item"]:
                            self.check_map_graphic(layer, name, kind, name, lists[0].loc)

    def check_picks(self):
        properties = self.properties
        marker_list = properties.get("marker_list")
        action = properties.get("marker_select")
        expected = {"building_air_base", "building_naval_base", "large_air_base"}
        configured = {key.split(".", 1)[1] for key in properties if key.startswith("icon_pick_class.")}
        for graphic in sorted(expected | configured):
            kind = properties.get("icon_pick_class." + graphic, "")
            source = properties.get("icon_pick_list." + kind, "")
            field = properties.get("icon_pick_field." + kind, "")
            views = [node for node in self.producers.get(source, []) if node.tag == "view"]
            query = views[0].get("source") if len(views) == 1 else source
            projections = [node for node in self.producers.get(query, []) if node.tag == "projection"]
            fields = {child.name for node in projections for child in node.blocks("field")}
            graphic_type = properties.get("badge_type", "").lower()
            resources = [node.loc for node, path in self.graphics[graphic_type, graphic] if path in self.loaded]
            checks = {
                "graphic": len(resources) == 1,
                "projection": len(projections) == 1 and projections[0].get("row_key") == "id" and field in fields,
                "marker": marker_list and marker_list != properties.get("marker_passive_list") and self.producers.get(marker_list),
                "action": self.actions.get(action),
                "levels": properties.get("icon_frame_query") in self.queries and properties.get("icon_pick_min_level"),
                "condition": properties.get("icon_pick_when") and properties.get("icon_pick_shift_when"),
            }
            missing = [key for key, present in checks.items() if not present]
            status = "check" if missing else "candidate"
            self.counts["icon-picks"][status] += 1
            self.record("picks", status, graphic, kind, source, field, query, *resources,
                        *[node.loc for node in projections], marker_list, action,
                        *[node.loc for node in self.actions.get(action, [])], ",".join(missing))
        for key, value in properties.items():
            if key.startswith("icon_pick_") or key in {"marker_box_when", "overlay_when"}:
                self.record("picks", "property", key, value)

    def event_image(self, node, picture):
        status = "unresolved" if picture else "unspecified"
        evidence = []
        for rule in self.image_candidates:
            if not picture:
                break
            if rule.get("source") != "event.fields.picture" or rule.get("source_leaf") != "yes":
                status = "rule-review"
                break
            if picture == "." or ".." in picture or any(char in "/\\:" or ord(char) < 32 for char in picture):
                status = "invalid"
                break
            key = rule.get("prefix") + picture + rule.get("suffix")
            evidence.append(rule.loc + "=" + key)
            if rule.get("kind") == "texture":
                relative = Path(key)
                if relative.anchor or ".." in relative.parts:
                    status = "rule-review"
                    break
                if (self.texture_root / relative).is_file():
                    status = "candidate-" + relative.suffix[1:].lower()
                    break
            elif rule.get("kind") == "sprite":
                if self.sprite_status(key) == "present":
                    status = "candidate-sprite"
                    break
            else:
                status = "rule-review"
                break
        self.counts["event-images " + node.tag][status] += 1
        options = len(node.blocks("option"))
        immediate = len(node.blocks("immediate"))
        self.counts["options " + node.tag][str(options)] += 1
        self.counts["immediate-blocks"][node.tag] += immediate
        self.record("event_images", status, picture or "-", node.tag, node.get("id") or "-", node.loc,
                    f"options={options}", f"immediate={immediate}", *evidence)

    def tip_fields(self, window, block, prefix=""):
        paths = self.choice_paths[window]
        keys = set(block.fields) | {child.tag for child in block.children}
        if not prefix:
            keys -= {"name", "ai_chance", "trigger"}
        projected = {path[len(prefix):].split("/")[0] for path in paths if path.startswith(prefix)}
        status = ("empty" if not keys else "none" if not keys & projected else
                  "partial" if keys - projected else "heads")
        self.counts["tip-heads " + window + " " + block.tag][status] += 1
        self.record("tips", window, block.tag, status, block.loc,
                    "matched=" + ",".join(sorted(keys & projected)),
                    "review=" + ",".join(sorted(keys - projected)))

    def pictures(self):
        candidates = defaultdict(list)
        directory = self.texture_root / "gfx/pictures/events"
        for path in sorted(directory.glob("*")):
            if path.suffix.lower() in {".dds", ".tga", ".png", ".bmp", ".jpg"} and path.is_file():
                candidates[path.stem.casefold()].append(path.name)
        for directory in ("events", "decisions"):
            totals = self.counts["content " + directory]
            for path in sorted((GAME / directory).rglob("*.txt")):
                relative = path.relative_to(GAME)
                totals["files"] += 1
                try:
                    document = parse(relative.as_posix(), self.read(relative))
                except ValueError as error:
                    totals["parse-review"] += 1
                    self.record("pictures", "parse-review", str(error))
                    continue
                for node in document.children:
                    if directory == "decisions" and node.tag == "diplomatic_decisions":
                        totals["entries"] += len(node.children)
                        for decision in node.children:
                            for block in decision.children:
                                if block.tag in {"allow", "effect"}:
                                    self.tip_fields("diplomatic_decision_entry", block, block.tag + "/")
                    elif directory == "events" and node.tag in {"country_event", "province_event"}:
                        totals[node.tag] += 1
                        window = "EventWindow" if node.tag == "country_event" else "Event_Province_Window"
                        for option in node.blocks("option"):
                            self.tip_fields(window, option)
                        picture = node.get("picture")
                        self.event_image(node, picture)
                        status = self.sprite_status(picture) if picture else "unspecified"
                        totals["picture-" + status] += 1
                        files = candidates.get(picture.casefold(), [])
                        if status == "unknown":
                            totals["loose-candidate" if files else "no-candidate"] += 1
                        self.record("pictures", status, picture or "-", node.tag, node.get("id") or "-", node.loc,
                                    *[sprite.loc for sprite, source in self.sprites.get(picture, []) if source in self.loaded],
                                    *["candidate=" + filename for filename in files])
                    else:
                        totals["other-top"] += 1
                        self.record("pictures", "other-top", node.tag, node.loc)

    def summary(self):
        for family, counts in sorted(self.focus_counts.items()):
            self.record("layers", family, sum(counts.values()),
                        *[f"{key}={value}" for key, value in sorted(counts.items())])
        selected = defaultdict(list)
        for path in sorted(self.loaded):
            name = path.as_posix()
            if name in self.hashes:
                selected[self.hashes[name]].append(name)
        for name, uses in self.static_uses.items():
            active = [path for node, path in self.sprites[name] if path in self.loaded]
            if len(active) == 1:
                self.file_counts[active[0]]["used"] += 1
                self.file_counts[active[0]]["refs"] += uses
        for row in self.rows["files"]:
            status, name = row.split("\t")[:2]
            path = Path(name)
            if status == "outside" and name in self.hashes:
                matches = selected.get(self.hashes[name], [])
                if matches:
                    self.counts["mirror-files"][path.suffix] += 1
                    self.record("mirrors", name, *matches, self.hashes[name])
            counts = self.file_counts[path]
            self.record("coverage", status, name, *[f"{key}={value}" for key, value in sorted(counts.items())])
        digest = hashlib.sha256()
        for path, checksum in sorted(self.hashes.items()):
            digest.update(f"{checksum}  {path}\n".encode("utf-8"))
            self.record("manifest", checksum, path)
        self.record("manifest", "audit", VERSION, hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
        self.record("manifest", "snapshot", len(self.hashes), digest.hexdigest())

    def run(self):
        suffixes = {".gui", ".gfx", ".sgui", ".sgfx"}
        files = sorted(path.relative_to(GAME) for path in GAME.rglob("*")
                       if path.suffix.lower() in suffixes | {".dasset"} and path.is_file())
        self.catalog(files)

        def priority(path):
            return min(((order, name) for order, name, asset, layer in self.sources[path] if layer),
                       default=(10**10, path.as_posix()))

        payloads = {path for path in files if path.suffix.lower() in suffixes} | set(self.sources)
        for path in sorted(payloads, key=priority):
            raw = self.read(path) if (GAME / path).is_file() else None
            status = "selected" if path in self.loaded else "outside"
            info = []
            for order, name, asset, layer in self.sources[path]:
                digest = raw is not None and hashlib.sha256(raw).hexdigest() == asset.get("asset_digest")
                if layer and not digest:
                    self.record("issues", "payload-digest-or-file", path, asset.loc)
                if layer:
                    self.counts["payload-digest"]["ok" if digest else "check"] += 1
                info.append(f"{order}:{asset.loc}:{','.join(layer or [])}:{'ok' if digest else 'check'}")
            self.record("files", status, path.as_posix(), *info)
            self.counts["files " + path.suffix][status] += 1
            self.counts["files " + path.parts[0] + path.suffix][status] += 1
            if path.parent == Path("presentation/interface"):
                self.counts["files interface" + path.suffix][status] += 1
            if raw is not None:
                self.payload(path, raw)
        for path in self.loaded:
            for order, name, asset, layer in self.sources[path]:
                entry = asset.blocks("properties")[0].get("entry_window")
                if layer and entry and not any(node.tag in WINDOW for node in self.templates.get(entry, [])):
                    self.record("issues", "entry-window?", entry, asset.loc)
        self.trace()
        self.check_buildings()
        for name, nodes in sorted(self.producers.items()):
            for node in nodes:
                self.record("providers", name, node.tag, node.loc, attributes(node, {
                    "list", "source", "query", "rows", "row_key", "key_source", "prefix"}),
                    *["merge=" + merge.get("source") for merge in node.blocks("merge")])
        for name, entries in sorted(self.sprites.items()):
            for node, path in entries:
                status = "selected" if path in self.loaded else "outside"
                self.counts["resource-declarations"][status] += 1
                textures = self.textures(node)
                if status == "selected" and any(item.startswith("missing:") for item in textures):
                    self.record("issues", "texture-path?", name, node.loc, *textures)
                self.record("sprites", status, name, node.loc, node.tag, node.get("noofframes", "1"),
                            self.sprite_status(name), *textures)
        self.widgets()
        self.routes()
        self.check_orders()
        self.check_maps()
        self.check_picks()
        self.pictures()
        self.summary()
        self.counts["desktop"]["roots"] = len(self.roots)
        self.counts["desktop"]["group-refs"] = len(self.rows["groups"])
        self.counts["edges"].update(row.split("\t")[0] for row in self.rows["edges"])
        self.counts["issues"].update(row.split("\t")[0] for row in self.rows["issues"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", choices=VIEWS, help="print tab-separated evidence instead of counts")
    parser.add_argument("--match", default="", help="case-insensitive regular expression on evidence rows")
    args = parser.parse_args()
    audit = Audit()
    audit.run()
    if args.list:
        match = re.compile(args.match, re.I)
        for row in audit.rows[args.list]:
            if match.search(row):
                print(row)
    else:
        for section, counts in sorted(audit.counts.items()):
            print(section, " ".join(f"{key}={value}" for key, value in sorted(counts.items())))


if __name__ == "__main__":
    main()

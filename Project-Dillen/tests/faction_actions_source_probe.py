"""Source-only checks; does not build, load a game, or read localisation."""

from decimal import Decimal
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "Dillen-Game"
NATIVE = GAME / "diplomacy/native"
TOKEN = re.compile(r'"[^"]*"|[{}=]|[^\s{}=]+')


def document(path):
    tokens = TOKEN.findall(re.sub(r"(?m)#.*$", "", path.read_text(encoding="utf-8-sig")))
    cursor = 0

    def entries(nested):
        nonlocal cursor
        result = []
        while cursor < len(tokens):
            key = tokens[cursor]
            cursor += 1
            if key == "}":
                assert nested, path
                return result
            if tokens[cursor:cursor + 1] != ["="]:
                assert key not in ("{", "="), (path, key)
                result.append((None, key))
                continue
            value = tokens[cursor + 1]
            cursor += 2
            result.append((key, entries(True) if value == "{" else value.strip('"')))
        assert not nested, path
        return result

    return entries(False)


def values(node, key):
    return [value for name, value in node if name == key]


def one(node, key):
    value, = values(node, key)
    return value


def equal(left, right):
    if type(left) is not type(right):
        return False
    if isinstance(left, dict):
        return left.keys() == right.keys() and all(equal(value, right[key]) for key, value in left.items())
    return left == right


def nodes(node, key):
    for name, value in node:
        if name == key:
            yield value
        if isinstance(value, list):
            yield from nodes(value, key)


class Record(dict):
    def __eq__(self, other):
        return self is other

    def __ne__(self, other):
        return self is not other


def candidates(scope, frames):
    root = one(scope, "root")
    if root == "collection":
        collection = evaluate(one(scope, "collection"), frames)
        pairs = collection.items() if isinstance(collection, dict) else enumerate(collection)
        result = [{"key": key, "value": value} for key, value in pairs]
    elif root == "static_definition_type":
        result = frames["definitions"][one(scope, "definition_type")]
    elif root == "entity_type":
        result = frames["entities"][one(scope, "type")]
    elif root == "component_owners":
        result = frames["owners"][one(scope, "type")]
    elif root == "role":
        result = [frames["roles"][one(scope, "role")]]
    elif root == "current":
        result = [frames["current"]]
    else:
        assert root == "named", root
        result = [frames[one(scope, "context")]]
    for steps in values(scope, "steps"):
        for relation in values(steps, "relation"):
            directions = one(relation, "direction")
            types = values(relation, "type") or [tag for _, tag in one(relation, "types")]
            reached = []
            for edge, source, target in frames["edges"]:
                if edge not in types:
                    continue
                for start, end, direction in ((source, target, "outgoing"), (target, source, "incoming")):
                    if directions in (direction, "both") and start in result and end not in reached:
                        reached.append(end)
            result = reached
    for item in result:
        local = {**frames, "current": item}
        for name in values(scope, "name"):
            local[name] = item
        if all(evaluate([entry], local) for filters in values(scope, "filters") for entry in filters):
            if all(evaluate(test, local) for test in values(scope, "where")):
                yield local


def evaluate(node, frames):
    if isinstance(node, str):
        if node == "$argument":
            return frames[node]
        if node in ("yes", "no"):
            return node == "yes"
        if re.fullmatch(r"-?\d+", node):
            return int(node)
        if re.fullmatch(r"-?\d+\.\d+", node):
            return Decimal(node)
        return node
    (operation, body), = node
    operand = lambda key: evaluate(one(body, key), frames)
    if operation == "scope_value":
        return frames[body]
    if operation == "field":
        target = operand("target") if values(body, "target") else frames[one(body, "context")]
        return target[one(body, "name")]
    if operation == "calendar":
        assert one(body, "part") == "units"
        return frames["now"]
    if operation == "context_condition":
        assert one(body, "namespace") == "dillen.diplomacy.faction"
        roles = {role: evaluate(expression, frames) for bound in values(body, "roles") for role, expression in bound}
        return frames["query"](operand("identity"), one(body, "predicate"), operand("subject"), roles)
    if operation == "object":
        assert not body
        return {}
    if operation in ("object_get", "object_set", "object_contains"):
        source, key = operand("object"), operand("key")
        if operation == "object_contains":
            return key in source
        if operation == "object_set":
            return {**source, key: operand("value")}
        value = source[key] if key in source else operand("default")
        assert type(value) is {"integer": int, "decimal": Decimal, "string": str, "boolean": bool}[one(body, "value_kind")]
        return value
    if operation == "binary":
        left, right = operand("left"), operand("right")
        return {"mul": lambda: left * right, "div": lambda: left / right,
                "add": lambda: left + right, "sub": lambda: left - right,
                "max": lambda: max(left, right)}[one(body, "op")]()
    if operation == "floor":
        return int(evaluate(body, frames).__floor__())
    if operation == "integer_range":
        return list(range(operand("begin"), operand("end")))
    if operation in ("compare", "object_filter"):
        def compare(left, right):
            exact = equal(left, right) if type(left) is dict else left == right
            return {"eq": lambda: exact, "ne": lambda: not exact, "gt": lambda: left > right,
                    "lt": lambda: left < right, "gte": lambda: left >= right, "lte": lambda: left <= right}[one(body, "op")]()
        if operation == "compare":
            return compare(operand("left"), operand("right"))
        return {key: item for key, item in operand("object").items()
                if compare(item[one(body, "field")], operand("value"))}
    if operation in ("and", "or", "not"):
        children = (evaluate(predicate, frames) for predicate in values(body, "predicate"))
        return all(children) if operation == "and" else any(children) if operation == "or" else not next(children)
    if operation in ("aggregate", "exists", "all"):
        selected = candidates(one(body, "scope"), frames)
        if operation == "aggregate":
            reduce = one(body, "reduce")
            if reduce == "count":
                return sum(1 for _ in selected)
            results = [evaluate(one(body, "value"), local) for local in selected]
            if reduce == "require_one":
                result, = results
                return result
            assert reduce == "sum"
            return sum(results)
        return (all if operation == "all" else any)(
            all(evaluate(test, local) for test in values(body, "predicate")) for local in selected)
    raise AssertionError(operation)


class FactionActions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.commands = document(NATIVE / "faction_actions.txt")
        cls.binding = one(one(document(NATIVE / "faction_actions.dsource"), "source_layout"), "binding")
        cls.operators = {one(operator, "name"): operator for operator in values(cls.binding, "operator")}

    def test_registration(self):
        inherited = {one(operator, "name")
                     for name in ("offer_commands", "pact_commands")
                     for operator in values(one(one(document(NATIVE / (name + ".dsource")), "source_layout"), "binding"), "operator")}
        known = inherited | self.operators.keys()
        for layout in values(self.binding, "interaction"):
            for command in values(self.commands, one(layout, "item_path")):
                for name in values(layout, "predicate") + values(layout, "effect"):
                    for operator, _ in one(command, name):
                        self.assertIn(operator, known)
                for option in values(command, "option"):
                    self.assertTrue(all(key == "option_id" or key in known for key, _ in option))
        roles = {one(layout, "item_path"): [one(role, "name") for role in values(layout, "context_role")]
                 for layout in values(self.binding, "interaction")}
        self.assertEqual(roles["selector"], ["recipient"])
        self.assertEqual(roles["admission"], ["recipient", "faction"])
        self.assertEqual(roles["sweep_terms"], ["recipient", "sender"])
        self.assertEqual(roles["war_pair"], ["recipient"])
        self.assertEqual(roles["proposal"], ["recipient", "faction"])
        self.assertEqual(roles["start"], roles["proposal"])
        self.assertEqual(roles["stop"], ["recipient", "faction", "pact"])
        self.assertEqual(roles["response"], ["offer"])
        self.assertEqual([one(option, "option_id") for option in values(one(self.commands, "response"), "option")], ["accept", "reject"])

    def check_program_calls(self):
        programs = {}

        def register(binding, commands):
            for layout in values(binding, "interaction"):
                for command in values(commands, one(layout, "item_path")):
                    program = (one(layout, "namespace"), one(command, "id"))
                    self.assertNotIn(program, programs)
                    programs[program] = (layout, command)

        register(self.binding, self.commands)
        for root, name in ((NATIVE, "war_actions"), (NATIVE, "commands"),
                           (GAME / "country/native", "allied_objectives"),
                           (GAME / "assembly/government", "law_source_layout"),
                           (GAME / "units", "native/theatre_partition")):
            binding = one(one(document(root / (name + ".dsource")), "source_layout"), "binding")
            register(binding, document(root / one(binding, "pattern")))

        external = []
        for caller, operation in self.operators.items():
            for kind in ("context_condition", "invoke_context"):
                for call in nodes(operation, kind):
                    program = (one(call, "namespace"), one(call, "identity"))
                    self.assertIn(program, programs, caller)
                    layout, command = programs[program]
                    self.assertEqual(one(layout, "identity"), "field:id")
                    roles = [binding for bound in values(call, "roles") for binding in bound]
                    declared = values(layout, "context_role")
                    self.assertCountEqual([key for key, _ in roles], [one(role, "name") for role in declared], program)
                    if kind == "context_condition":
                        predicate = one(call, "predicate")
                        self.assertIn(predicate, values(layout, "predicate"), program)
                        self.assertTrue(one(command, predicate), program)
                    elif values(call, "entry"):
                        self.assertEqual(one(layout, "choice_identity"), "field:option_id")
                        choices = values(command, one(layout, "choice"))
                        self.assertIn(one(call, "entry"), [one(option, "option_id") for option in choices], program)
                    else:
                        self.assertTrue(one(command, one(layout, "effect")), program)
                    if program[0] == "dillen.diplomacy.faction":
                        continue
                    self.assertFalse(values(call, "entry"), program)
                    subject = one(one(call, "subject"), "scope_value") if kind == "context_condition" else one(call, "target")
                    war_command = program[0] == "dillen.war.commands"
                    self.assertEqual(one(layout, "subject_type"), "dillen.war" if war_command else "dillen.country", program)
                    for role in declared:
                        self.assertEqual(one(role, "entity_type"), "dillen.country", program)
                        self.assertEqual((one(role, "cardinality"), one(role, "missing")),
                                         ("zero_or_one", "missing") if war_command else ("exactly_one", "fault"), program)
                    external.append((caller, kind, "::".join(program), tuple(values(call, "predicate")), subject,
                                     tuple((key, one(expression, "scope_value")) for key, expression in roles)))
        self.assertCountEqual(external, [
            ("enemy_impact_known", "context_condition", "dillen.diplomacy.war_actions::pair_facts",
             ("pair_routes_known",), "actor", (("recipient", "other"),)),
            ("inherit_leader_wars", "invoke_context", "dillen.war.commands::join_attacker",
             (), "conflict", (("participant", "entrant"),)),
            ("inherit_leader_wars", "invoke_context", "dillen.war.commands::join_defender",
             (), "conflict", (("participant", "entrant"),)),
            ("join_patron_faction", "invoke_context", "dillen.allied_objectives::clear", (), "dependent", ()),
            ("enter_camp", "invoke_context", "dillen.allied_objectives::clear", (), "entrant", ()),
            ("join_patron_faction", "invoke_context", "dillen.force.theatre::admit", (), "dependent", ()),
            ("enter_camp", "invoke_context", "dillen.force.theatre::admit", (), "entrant", ()),
            ("admit_letter", "invoke_context", "dillen.assembly.law::diplomacy_changed", (), "joiner", ()),
            ("admit_letter", "invoke_context", "dillen.assembly.law::diplomacy_changed", (), "puppet", ()),
        ])

    def test_referenced_contract_fields_and_program_roles(self):
        self.check_program_calls()
        components = {}
        relations = set()
        for area in ("common", "country", "diplomacy", "units", "history", "map", "events"):
            for path in (GAME / area).rglob("*.dcomponent"):
                schema = one(document(path), "component_schema")
                components[one(schema, "name")] = {one(field, "name") for field in values(one(schema, "fields"), "field")}
            for path in (GAME / area).rglob("*.drelation"):
                relations.add(one(one(document(path), "relation_schema"), "name"))
        for operation in self.operators.values():
            for read in nodes(operation, "field"):
                if isinstance(read, list) and values(read, "source") == ["component"]:
                    self.assertIn(one(read, "name"), components[one(read, "component")])
            for write in nodes(operation, "set_component_field"):
                self.assertIn(one(write, "field"), components[one(write, "component")])
            for relation in nodes(operation, "relation"):
                if isinstance(relation, str):
                    self.assertIn(relation, relations)
                else:
                    kinds = values(relation, "type") or [kind for _, kind in one(relation, "types")]
                    self.assertTrue(set(kinds) <= relations)

    def test_costs_and_lifetimes_match_local_defines(self):
        defines = dict(re.findall(r"(?m)^\s*(\w+)\s*=\s*(-?[\d.]+),", (GAME / "common/defines.lua").read_text(encoding="utf-8-sig")))
        commands = {one(command, "id"): command for _, command in self.commands}
        for kind, key, charge in (("invite_faction", "INVITE_FACTION_INFLUENCE_COST", False),
                                  ("join_faction", "JOIN_FACTION_INFLUENCE_COST", False),
                                  ("start_align", "ALIGN_INFLUENCE_COST", True), ("stop_align", "ALIGN_INFLUENCE_COST", False),
                                  ("start_influence", "INFLUENCE_INFLUENCE_COST", True)):
            command = commands[kind]
            self.assertEqual(Decimal(one(one(command, "trigger"), "can_spend_influence")), Decimal(defines[key]))
            spent = values(one(command, "effect"), "spend_influence")
            self.assertEqual(list(map(Decimal, spent)), [Decimal(defines[key])] if charge else [])
        for key, expected in (("INVITE_FACTION_INFLUENCE_COST", 0), ("JOIN_FACTION_INFLUENCE_COST", 0),
                              ("JOIN_FACTION_NEUTRALITY", 25), ("INVITE_FACTION_NEUTRALITY", 25), ("FACTION_JOIN_DIST", 50),
                              ("DAYS_OF_ALIGN_RELATION_CHANGE", -1), ("DAYS_OF_INFLUENCE_RELATION_CHANGE", -1),
                              ("INFLUENCE_UPKEEP", 1), ("WARDEC_WAR_DIPLOMACY_HIT", 100)):
            self.assertEqual(Decimal(defines[key]), expected)

    def check_point(self, point, corner):
        group = {"faction": {"tag": "axis"}, "position": dict(zip(("x", "y"), map(Decimal, corner)))}
        frames = {"current": {"alignment": point}, "roles": {"faction": {"identifier": "axis"}},
                  "definitions": {"dillen.ideology_group.definition": [group]}}
        actual = evaluate(one(self.operators["within_join_distance"], "predicate_body"), frames)
        expected = len(point) == 2 and sum(int((Decimal(limit) - value) ** 2 * 1000)
                                           for limit, value in zip(corner, (point["x"], point["y"]))) < 2500000
        self.assertEqual(actual, expected, (point, corner))

    def test_strict_join_distance(self):
        for point in ({}, {"x": 0}, {"x": 0, "y": -196}, {"x": 30, "y": -106},
                      {"x": Decimal("29.99"), "y": -106}, {"x": Decimal("30.01"), "y": -106},
                      {"x": -30, "y": Decimal("-106.01")}, {"x": 0, "y": Decimal("-146.00")}):
            self.check_point(point, (0, -146))

    def test_original_history_coordinate_types(self):
        coordinates = re.compile(r"\balignment\s*=\s*\{\s*x\s*=\s*([-\d.]+)\s+y\s*=\s*([-\d.]+)\s*\}")
        seen = set()
        for path in (GAME / "history/countries").glob("*.txt"):
            source = re.sub(r"(?m)#.*$", "", path.read_bytes().decode("latin-1"))
            for pair in coordinates.findall(source):
                seen.add(pair)
        self.assertGreater(len(seen), 10)
        for pair in seen:
            point = dict(zip(("x", "y"), (Decimal(value) if "." in value else int(value) for value in pair)))
            for corner in ((200, 200), (0, -146), (-200, 200)):
                self.check_point(point, corner)

    def test_leadership_uses_seat_then_registry(self):
        first = Record(source_tag="ENG", generation=0, faction_known=True)
        second = Record(source_tag="FRA", generation=0, faction_known=True)
        unknown = Record(source_tag="GER", generation=0, faction_known=False)
        camp = Record(identifier="allies")
        registry = [{"source_tag": "FRA", "position": 6}, {"source_tag": "ENG", "position": 2},
                    {"source_tag": "GER", "position": 1}]
        frames = {"edges": [("dillen.country.in_faction", second, camp), ("dillen.country.in_faction", first, camp)],
                  "definitions": {"dillen.country.registry_position": registry}, "entities": {"dillen.country": [second, first]}}
        leads = one(self.operators["first_seat"], "predicate_body")
        self.assertTrue(evaluate(leads, {**frames, "current": first}))
        self.assertFalse(evaluate(leads, {**frames, "current": second}))
        first["generation"] = 10
        self.assertTrue(evaluate(leads, {**frames, "current": second}))
        frames["entities"]["dillen.country"].append(unknown)
        self.assertFalse(evaluate(leads, {**frames, "current": second}))
        unknown["faction_known"] = True
        self.assertTrue(evaluate(leads, {**frames, "current": second}))

    def test_frozen_stop_never_substitutes_a_replacement(self):
        actor, peer, faction = Record(), Record(), Record()
        expired, live = Record(kind="align", ended_units=170), Record(kind="align", ended_units=-1)
        graph = [("dillen.diplomacy.faction_pact_" + name, pact, target)
                 for pact in (expired, live) for name, target in (("actor", actor), ("recipient", peer), ("faction", faction))]
        def matches(selected):
            frames = {"current": actor, "$argument": "align", "edges": graph,
                      "roles": {"recipient": peer, "faction": faction, "pact": selected}}
            return evaluate(one(self.operators["selected_pact"], "predicate_body"), frames)
        self.assertFalse(matches(expired))
        self.assertTrue(matches(live))
        expired["ended_units"] = -1
        self.assertFalse(matches(live))

    def test_offer_direction_and_choice_recheck(self):
        letter, actor, recipient = Record(), Record(), Record()
        edges = [("dillen.diplomacy.offer_sender", letter, actor), ("dillen.diplomacy.offer_recipient", letter, recipient)]
        body = one(self.operators["admit_letter"], "body")
        self.assertEqual(one(next(nodes(one(body, "trigger"), "context_condition")), "predicate"), "can_accept")
        self.assertEqual(one(body, "require_trigger"), "yes")
        for kind, owner, entrant in (("invite_faction", actor, recipient), ("join_faction", recipient, actor)):
            letter["kind"] = kind
            for role, expected in (("camp_owner", owner), ("joiner", entrant)):
                selected = next(scope for scope in nodes(body, "scope") if values(scope, "name") == [role])
                results = list(candidates(selected, {"edges": edges, "letter": letter}))
                self.assertEqual(len(results), 1)
                self.assertIs(results[0][role], expected)
        for name in ("issue_membership_offer", "decline_letter"):
            self.assertNotIn("dillen.country.in_faction", [one(edge, "relation") for edge in nodes(self.operators[name], "add_relation")])

    def test_addressed_reply_window_and_changed_faction(self):
        owner = Record(source_tag="ENG", generation=0, active=True, faction_known=True, government_in_exile=False)
        entrant = Record(source_tag="AUS", generation=0, active=True, faction_known=True, government_in_exile=False)
        camp, different, clock = Record(identifier="allies"), Record(identifier="axis"), Record(initialized=True)
        letter = Record(kind="invite_faction", status="pending", created_units=100)
        edges = [("dillen.diplomacy.offer_sender", letter, owner), ("dillen.diplomacy.offer_recipient", letter, entrant),
                 ("dillen.diplomacy.offered_faction", letter, camp), ("dillen.country.in_faction", owner, camp)]
        programs = {one(command, "id"): command for _, command in self.commands}
        shared = one(one(document(NATIVE / "offer_commands.dsource"), "source_layout"), "binding")
        operators = {one(op, "name"): op for op in values(shared, "operator")}
        operators.update(self.operators)
        frames = {"edges": edges, "owners": {"dillen.world.clock": [clock]}, "entities": {"dillen.country": [owner, entrant]},
                  "now": 196, "definitions": {"dillen.country.registry_position": [dict(source_tag="ENG", position=2), dict(source_tag="AUS", position=34)]}}

        def query(identity, predicate, subject, roles):
            return all(evaluate(one(operators[name], "predicate_body"), {**frames, "current": subject, "roles": roles,
                                                                         "$argument": evaluate(argument, frames)})
                       for name, argument in one(programs[identity], predicate))

        frames["query"] = query
        def reply(predicate, subject=entrant):
            return query("respond", predicate, subject, {"offer": letter})
        self.assertTrue(reply("can_accept"))
        self.assertFalse(reply("trigger", owner))
        edges[-1] = ("dillen.country.in_faction", owner, different)
        self.assertFalse(reply("can_accept"))
        self.assertTrue(reply("trigger"))
        for hour in (197, 99):
            frames["now"] = hour
            self.assertFalse(reply("trigger"))
        frames["now"] = 196
        for status in ("accepted", "rejected", "expired"):
            letter["status"] = status
            self.assertFalse(reply("trigger"))

    def test_inherited_war_side_limits_and_overlord(self):
        leader, entrant, master, enemy = Record(), Record(), Record(), Record()
        conflict = Record(values={"limited": True})
        frames = {"camp_owner": leader, "entrant": entrant, "edges": []}
        scopes = [scope for scope in nodes(self.operators["inherit_leader_wars"], "scope") if values(scope, "name") == ["conflict"]]
        def turns(side, as_subject, master_fights, already=False):
            opposite = "defender" if side == "attacker" else "attacker"
            frames["edges"] = [("dillen.war." + side, conflict, leader), ("dillen.war." + opposite, conflict, enemy)]
            if as_subject:
                frames["edges"].append(("dillen.diplomacy.overlord", entrant, master))
            if master_fights:
                frames["edges"].append(("dillen.war." + side, conflict, master))
            if already:
                frames["edges"].append(("dillen.war." + opposite, conflict, entrant))
            return [len(list(candidates(scope, frames))) for scope in scopes]
        self.assertEqual(turns("attacker", False, False), [0, 0])
        self.assertEqual(turns("defender", False, False), [0, 1])
        conflict["values"]["limited"] = False
        self.assertEqual(turns("attacker", False, False), [1, 0])
        self.assertEqual(turns("attacker", True, False), [0, 0])
        self.assertEqual(turns("attacker", True, True), [1, 0])
        self.assertEqual(turns("attacker", True, True, already=True), [0, 0])

    def test_upkeep_uses_creation_order_not_entity_iteration(self):
        oldest, newest, middle = [Record(kind="influence", ended_units=-1, ordinal=number) for number in (2, 8, 5)]
        alignment = Record(kind="align", ended_units=-1, ordinal=1)
        paying = Record(amounts={"diplo_influence": Decimal("1.50")})
        edges = [("dillen.diplomacy.faction_pact_actor", pact, paying) for pact in (newest, alignment, middle, oldest)]
        body = one(self.operators["maintain_faction_pacts"], "body")
        shortfall = next(test for test in nodes(body, "trigger") if any(values(scope, "name") == ["older"] for scope in nodes(test, "scope")))
        due, = [one(write, "value") for write in nodes(body, "set_component_field") if one(write, "field") == "upkeep_due"]
        frames = {"edges": edges, "paying": paying}
        self.assertEqual(evaluate(due, frames), Decimal("3.00"))
        paying["upkeep_due"] = Decimal("3.00")
        for pact in (middle, newest, oldest):
            if evaluate(shortfall, {**frames, "considered": pact}):
                pact["ended_units"] = 200
        self.assertEqual([pact["ended_units"] for pact in (oldest, middle, newest, alignment)], [-1, 200, 200, -1])
        balance, = [one(write, "value") for write in nodes(body, "set_component_field") if one(write, "field") == "amounts"]
        self.assertEqual(evaluate(balance, frames)["diplo_influence"], Decimal("0.00"))


if __name__ == "__main__":
    unittest.main()

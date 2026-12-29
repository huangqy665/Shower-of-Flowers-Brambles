"""Replay a prepared date with the official CLI and audit public component snapshots."""
import argparse
import hashlib
import os
import re
import subprocess
import tempfile
from collections import Counter
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CLOCK = "dillen.world.clock"
SUPPLY = "dillen.supply.world"
IDENTITY = "dillen.country.identity"
COUNTRY = ["dillen.country." + name for name in (
    "lifecycle", "stockpiles", "daily", "startup_production", "political_pools",
    "political_leadership", "resource_initialization", "startup_supplies", "projects", "officers", "ai")]
INITIALIZE = b"context=dillen.ai.session::initialize committed=yes"
MATERIALS = (b"supplies", b"fuel", b"money", b"energy", b"metal", b"rare_materials", b"crude_oil")


def component_id(name):
    value = 14695981039346656037
    for byte in ("component_type:" + name).encode("ascii"):
        value = (value ^ byte) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return f"0x{value:X}"


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def exchange(host, commands):
    if commands:
        batch = ("\n".join([*commands, "status", ""])).encode("ascii")
        require(len(batch) <= 2048, "oversize CLI command batch")
        host.stdin.write(batch)
        host.stdin.flush()
    for line in host.stdout:
        if line.startswith(b"queued="):
            return
        yield line
    raise ValueError("CLI exited before status")


def components(host, keys):
    for offset in range(0, len(keys), 24):
        batch = keys[offset:offset + 24]
        names = {(owner, component_id(name)): name for owner, name in batch}
        commands = [f"show component {owner} {kind}" for owner, kind in names]
        identity = None
        for line in exchange(host, commands):
            if line.startswith(b"component owner="):
                if identity is not None:
                    yield identity[0], identity[1], fields
                owner, kind = (item.split(b"=")[1].decode() for item in line.split()[1:3])
                require((owner, kind) in names, f"unexpected component {owner}/{kind}")
                identity = owner, names.pop((owner, kind))
                fields = {}
            elif identity is not None and line.startswith(b"  "):
                key, value = line[2:].rstrip(b"\r\n").split(b"=", 1)
                require(key not in fields, f"duplicate field {identity} {key}")
                fields[key] = value
        if identity is not None:
            yield identity[0], identity[1], fields
        require(not names, f"missing components: {list(names)[:3]}")


def registry(host):
    owners = []
    worlds = []
    identity = component_id(IDENTITY).encode()
    clock = component_id(CLOCK).encode()
    for line in exchange(host, ["list components"]):
        if line.startswith(b"owner="):
            owner, kind = line.split(maxsplit=2)[:2]
            if kind[5:] == identity:
                owners.append(owner[6:].decode())
            elif kind[5:] == clock:
                worlds.append(owner[6:].decode())
    require(len(worlds) == 1 and owners, "missing or ambiguous world/country registry")
    tags = {fields[b"source_tag"].strip(b'"').decode(): owner
            for owner, _, fields in components(host, [(owner, IDENTITY) for owner in owners])}
    require(len(tags) == len(set(owners)) == len(owners), "non-unique registered country")
    return worlds[0], tags


def check_reservations(invasion, owner, hour, reserved):
    if invasion == b"{}":
        return
    plans, _, ledger = invasion.partition(b"taken: {")
    members = []
    for group in re.findall(rb"(?:fleets|land): \[([^\]]*)\]", plans):
        if not group:
            continue
        identities = re.findall(rb'"(0:\d+:\d+)"', group)
        require(len(identities) == group.count(b",") + 1, f"t={hour} invalid invasion members {owner}")
        members.extend(identities)
    taken = re.findall(rb"(0:\d+:\d+): true", ledger)
    require(len(members) == len(set(members)) and Counter(members) == Counter(taken),
            f"t={hour} inconsistent invasion reservations {owner}")
    require(reserved.isdisjoint(taken), f"t={hour} invasion member reserved by multiple countries {owner}")
    reserved.update(taken)


def check_stocks(fields, owner, hour):
    top = re.sub(rb"\{[^{}]*\}", b"", fields[b"amounts"][1:-1])
    amounts = dict(re.findall(rb"(\w+): ([-+0-9.eE]+)(?=,|$)", top))
    for kind in MATERIALS + (b"manpower", b"spies", b"diplo_influence"):
        require(kind in amounts, f"t={hour} missing {kind} for {owner}")
    if fields[b"capital_pool"] != b"{}" and hour and hour % 24 == 0:
        for kind in MATERIALS:
            require(-1e-8 <= float(amounts[kind]) <= 99999.0 + 1e-8,
                    f"t={hour} out of bounds {kind}={amounts[kind]} for {owner}")


def check_unit_supplies(fields, owner, hour, floor):
    base = re.search(rb"\bbase_supplies: ([^,}]+)", fields[b"inputs"])
    if base:
        require(float(base[1]) >= floor, f"t={hour} low base supplies {owner}: {base[1]}")
    known = fields[b"demand_known"] == b"true"
    if known:
        demand = dict(re.findall(rb"\b(supplies|fuel): ([^,}]+)", fields[b"demand"]))
        require(float(demand[b"supplies"]) >= (floor if base else 0.0) and float(demand[b"fuel"]) >= 0.0,
                f"t={hour} invalid demand {owner}: {demand}")
    for resource, value in re.findall(rb"\b(supplies|fuel): ([^,}]+)", fields[b"carried"]):
        require(float(value) >= 0.0, f"t={hour} negative transfer {owner} {resource}: {value}")
    return base is not None, known


def check_unit_attributes(fields, owner, hour, floor):
    base = None
    for key in (b"paid_attributes", b"paid_effective_attributes"):
        rate = re.search(rb"\bsupply_consumption: ([^,}]+)", fields[key])
        if not rate:
            continue
        value = float(rate[1])
        require(value >= floor, f"t={hour} low {key} supply rate {owner}: {value}")
        if key == b"paid_attributes":
            base = value
    if fields[b"paid_supply_nonpositive"] == b"true":
        require(base == floor, f"t={hour} conversion marker without a minimum rate {owner}: {base}")
    return base is not None


def snapshot(host, keys, hour, evidence, updates, supply_floor=None, prior_units=None):
    if supply_floor is not None:
        kind = component_id("dillen.supply.unit").encode()
        units = [line.split()[0][6:].decode() for line in exchange(host, ["list components"])
                 if line.startswith(b"owner=") and line.split()[1][5:] == kind]
        require(units and len(units) == len(set(units)), f"t={hour} missing or duplicate unit components")
        keys = keys + [(owner, name) for owner in units for name in ("dillen.supply.unit", "dillen.force.military")]
    demand_states = {}
    paid_rates = 0
    seats = set()
    parts = set()
    reserved = set()
    exiles = set()
    waiting = set()
    origin = None
    for owner, name, fields in components(host, keys):
        digest = hashlib.sha256()
        for key, value in fields.items():
            digest.update(key + b"=" + value + b"\n")
        evidence[hour, owner, name] = digest.digest()
        if name == CLOCK:
            require(fields[b"initialized"] == b"true" and fields[b"origin_tick"] == b"0", "invalid clock origin")
            origin = int(fields[b"origin_units"])
        elif name == SUPPLY:
            require(origin is not None and fields[b"mode"] == b'"network"', "missing clock or supply network")
            day = (origin + hour) // 24 if hour >= 24 else -1
            require(int(fields[b"last_network_day"]) == day and int(fields[b"days"]) == hour // 24,
                    f"t={hour} supply settlement mismatch")
            require(fields[b"warmup_completed"] == b"true" and int(fields[b"warmup_iterations"]) > 0
                    and fields[b"warmup_iteration"] == fields[b"warmup_iterations"]
                    and fields[b"province_gaps"] == fields[b"unit_gaps"] == b"0", f"t={hour} supply gaps")
        elif name == "dillen.supply.unit":
            demand_states[owner] = check_unit_supplies(fields, owner, hour, supply_floor)
        elif name == "dillen.force.military":
            paid_rates += check_unit_attributes(fields, owner, hour, supply_floor)
        elif name == "dillen.country.lifecycle":
            if fields[b"government_in_exile"] == b"true":
                exiles.add(owner)
        elif name == "dillen.country.stockpiles":
            check_stocks(fields, owner, hour)
            seat = fields[b"capital_pool"]
            if seat != b"{}":
                require(owner not in exiles, f"t={hour} exile still claims capital pool {owner}")
                require(seat not in seats, f"t={hour} duplicate capital pool {owner} {seat}")
                seats.add(seat)
        elif name == "dillen.country.daily":
            prior_day, prior_count = updates.get(owner, (0, 0))
            count = int(fields[b"day_updates"])
            require(0 <= count - prior_count <= hour // 24 - prior_day,
                    f"t={hour} invalid day_updates {owner}: {prior_count} -> {count}")
            updates[owner] = hour // 24, count
        elif name == "dillen.country.political_pools" and hour >= 24:
            days = dict(re.findall(rb"(\w+): (\d+)", fields[b"last_days"]))
            for pool in (b"spies", b"diplo_influence"):
                require(int(days.get(pool, -1)) == (origin + hour) // 24,
                        f"t={hour} {pool} not settled {owner}")
        elif name == "dillen.country.ai":
            check_reservations(fields[b"invasion"], owner, hour, reserved)
        elif name == "dillen.country.projects":
            if b'state: "ready_military"' in fields[b"completed"]:
                waiting.add(owner)
        elif name == "dillen.country.officers":
            sources = fields[b"sources"]
            members = re.findall(rb"part: (ref\(0,[^)]+\))", sources)
            require(sources.count(b"part:") == len(members), f"t={hour} invalid roster {owner}")
            for member in members:
                require(member not in parts, f"t={hour} duplicate part {owner} {member}")
                parts.add(member)
            costs = re.findall(rb"officers: ([-+0-9.eE]+)[,}]", sources)
            require(len(costs) == len(members), f"t={hour} missing roster charge {owner}")
            required = fields.get(b"required", b"null")
            if required == b"null":
                require(not members, f"t={hour} unpriced roster {owner}")
            else:
                difference = float(required) - sum(map(float, costs))
                require(difference >= -1e-6 and (difference <= 1e-6 or owner in waiting),
                        f"t={hour} unmatched officer charge {owner}: {difference}")
    if supply_floor is not None:
        demand_counts = Counter(demand_states.values())
        require(demand_counts[True, True] > 0, f"t={hour} no known direct unit demand")
        print(f"t={hour} unit_supplies={sum(demand_counts.values())} direct_known={demand_counts[True, True]} "
              f"base_only={demand_counts[True, False]} other_known={demand_counts[False, True]} "
              f"paid_rates={paid_rates}", flush=True)
        if prior_units is not None:
            prior_base_only = {owner for owner, state in prior_units.items() if state == (True, False)}
            base_only = {owner for owner, state in demand_states.items() if state == (True, False)}
            print(f"t={hour} base_only_new={len(base_only - prior_units.keys())} "
                  f"base_only_carried={len(prior_base_only & base_only)} "
                  f"previously_known={sum(prior_units[owner][1] for owner in base_only & prior_units.keys())} "
                  f"settled={sum(demand_states.get(owner) == (True, True) for owner in prior_base_only)} "
                  f"removed={len(prior_base_only - demand_states.keys())}", flush=True)
    print(f"t={hour} components={len(keys)} pools={len(seats)} parts={len(parts)} "
          f"pending_owners={len(waiting)} reserved={len(reserved)} exiles={len(exiles)}", flush=True)
    return demand_states


def inspect_trace(stream, last_hour, mechanisms):
    stream.seek(0)
    invocations = {}
    calls = Counter()
    initialization = Counter()
    notices = Counter()
    peak = (0, "")
    parent_or_cancelled = 0
    for line in stream:
        if line.startswith(b"DILLEN_INIT "):
            initialization[line.split()[3].rstrip(b":")] += 1
        elif line.startswith(b"DILLEN_ALGORITHM "):
            tick, identity, _, work = (item.split(b"=")[1] for item in line.split()[1:])
            key = int(tick), identity.decode()
            require(key not in invocations, f"duplicate algorithm {key}")
            invocations[key] = int(work)
        elif line.startswith(b"DILLEN_LUA_NOTICE call="):
            notices[line.split()[1].decode()] += 1
        elif line.startswith(b"DILLEN_LUA call="):
            name, work = (item.split(b"=")[1].decode() for item in line.split()[1:3])
            if b"status=parent work budget or execution cancelled" in line:
                parent_or_cancelled += 1
            else:
                require(line.rstrip().endswith(b"status=ok"), line[:240])
            peak = max(peak, (int(work), name))
            calls[name] += 1
        elif line.startswith((b"algorithm=", b"error:")):
            raise ValueError(line[:240])
    require(initialization[b"bookmark_hit"] == initialization[b"content_hit"] == 1
            and not any(initialization[key] for key in (b"compile_complete", b"initialize_program", b"build_world")),
            f"not a prepared run: {initialization}")
    ids = {identity for tick, identity in invocations}
    require(len(ids) == mechanisms > 0 and len(invocations) == last_hour * mechanisms
            and all(1 <= tick <= last_hour for tick, identity in invocations), "incomplete hourly ledger")
    print(f"algorithms={len(invocations)} lua={sum(calls.values())} parent_or_cancelled={parent_or_cancelled} peak={peak} "
          f"notices={dict(notices)}")
    return invocations, calls


def replay(args, serial):
    env = dict(os.environ, DILLEN_INITIALIZATION_MODE="required", DILLEN_INITIALIZATION_TRACE="1",
               DILLEN_CLOCK_PROFILE="1", DILLEN_LUA_TRACE="1")
    env.pop("DILLEN_WORKER_THREADS", None)
    env.pop("DILLEN_CONTEXT_PROFILE", None)
    if serial:
        env["DILLEN_WORKER_THREADS"] = "1"
    print(f"date={args.date} player={args.player} workers={env.get('DILLEN_WORKER_THREADS', 'default')}", flush=True)
    command = [args.binary.resolve(), "--session", "Dillen-Game/assembly/game.dsession",
               "--date", args.date, "--no-prompt"]
    evidence = {}
    with tempfile.TemporaryFile() as trace:
        with subprocess.Popen(command, cwd=ROOT, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=trace) as host:
            try:
                status = b"".join(exchange(host, []))
                match = re.search(rb" mechanisms=(\d+)", status)
                require(match, "CLI did not publish an initial mechanism count")
                mechanisms = int(match[1])
                world, tags = registry(host)
                require(args.player in tags, f"unknown country {args.player}")
                keys = [(world, CLOCK), (world, SUPPLY)] + [(owner, name) for owner in tags.values() for name in COUNTRY]
                bind = f"context invoke dillen.ai.session::initialize {world} - player={tags[args.player]} --budget=16000000"
                require(INITIALIZE in b"".join(exchange(host, [bind])), "player activation failed")
                updates = {}
                prior_units = snapshot(host, keys, 0, evidence, updates, args.unit_supply_floor)
                previous = 0
                for hour in args.hours:
                    lines = exchange(host, [f"tick {hour - previous}"])
                    require(f"tick={hour} revision=".encode() in b"".join(lines), f"t={hour} clock mismatch")
                    prior_units = snapshot(host, keys, hour, evidence, updates, args.unit_supply_floor, prior_units)
                    previous = hour
                host.communicate(b"quit\n")
                require(not host.returncode, f"CLI exit {host.returncode}")
            except BaseException:
                if host.poll() is None:
                    host.kill()
                host.wait()
                trace.seek(max(0, trace.tell() - 1500))
                print(trace.read().decode("utf-8", "replace"))
                raise
        algorithms, calls = inspect_trace(trace, args.hours[-1], mechanisms)
    return evidence, algorithms, calls


def compare(label, left, right):
    different = [key for key in left.keys() | right.keys() if left.get(key) != right.get(key)]
    require(not different, f"{label} mismatch: {sorted(different)[:5]}")
    print(f"identical {label}={len(left)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/frontend-test/bin/Release/project-dillen.exe")
    parser.add_argument("--date", required=True)
    parser.add_argument("--player", required=True)
    parser.add_argument("--hours", type=int, nargs="+", default=[8, 9, 12, 13, 23, 24])
    parser.add_argument("--compare-serial", action="store_true")
    parser.add_argument("--unit-supply-floor", type=float, help="audit all unit demand, paid attributes and transfers at each checkpoint")
    args = parser.parse_args()
    if args.unit_supply_floor is not None and not 0.0 < args.unit_supply_floor < float("inf"):
        parser.error("--unit-supply-floor must be positive and finite")
    if args.hours[0] < 1 or args.hours != sorted(set(args.hours)):
        parser.error("--hours must be strictly increasing positive checkpoints")
    try:
        evidence, algorithms, calls = replay(args, False)
        if args.compare_serial:
            serial, single, other = replay(args, True)
            compare("algorithms", algorithms, single)
            compare("snapshots", evidence, serial)
            print("extra default", (calls - other).most_common(10), "extra serial", (other - calls).most_common(10))
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"audit failed: {error}\n")


if __name__ == "__main__":
    main()

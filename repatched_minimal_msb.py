"""Full-game map setup for repatched_companion's dinput8.dll (offline use only).

    python repatched_minimal_msb.py "C:\\path\\to\\DarkSoulsRemastered.exe" [--restore]
"""
import logging, shutil, sys, traceback
from pathlib import Path

# soulstruct's log handler calls Path(source_file).as_uri() on every message, which raises inside a
# PyInstaller exe (source paths are relative there). Replace it before any other soulstruct import,
# because soulstruct can log while it is still being imported.
import soulstruct.logging_utils as soulstruct_log


def _plain_emit(handler, record):
    if record.levelno >= logging.WARNING:
        print(f"{record.levelname}: {record.getMessage()}")


soulstruct_log.BasicRichHandler.emit = _plain_emit
soulstruct_log._SoulstructFormatter.format = lambda formatter, record: f"{record.levelname}: {record.getMessage()}"

from soulstruct.containers import Binder
from soulstruct.base.ai.luainfo import LuaInfo
from soulstruct.base.ai.luagnl import LuaGNL
from soulstruct.base.text.fmg import FMG
from soulstruct.darksouls1r.params import GameParamBND
from soulstruct.darksouls1r.maps import MSB
from soulstruct.darksouls1r.events import EMEVD



GAME = BACKUP = Path()  # set by configure()
CONFIG_FILE = "repatched_config.txt"  # read by dinput8.dll

# name -> (weapon, shield, armor-set prefix). None keeps Solaire's own equipment.
def _set(weapon, shield, armor):
    return {"RightHandWeapon1": weapon, "LeftHandWeapon1": shield,
            "HeadArmor": f"{armor} Helm", "BodyArmor": f"{armor} Armor",
            "HandsArmor": f"{armor} Gauntlets", "LegsArmor": f"{armor} Leggings"}

PRESETS = {
    "Black Knight": _set("Black Knight Sword", "Black Knight Shield", "Black Knight"),
    "Silver Knight": _set("Silver Knight Straight Sword", "Silver Knight Shield", "Silver Knight"),
    "Solaire": None,
    "Elite Knight": _set("Longsword", "Crest Shield", "Elite Knight"),
    "Black Iron Tarkus": _set("Greatsword", "Black Iron Greatshield", "Black Iron"),
    "Havel": _set("Dragon Tooth", "Havel's Greatshield", "Havel's"),
    "Siegmeyer": _set("Zweihander", "Pierce Shield", "Catarina"),
}
# name -> (text to find in the NPC's in-game name, description). Only Solaire's ID is fixed.
AIS = {
    "Solaire (Default)": (None, "Balanced sword-and-shield knight. Tested."),
    "Lautrec (experimental)": ("Lautrec", "Guarded dual-weapon duelist. Not yet tested."),
    "Tarkus (experimental)": ("Tarkus", "Heavy, forward-pressing greatsword fighter. Not yet tested."),
    "Mildred (experimental)": ("Mildred", "Aggressive close-range attacker. Not yet tested."),
}
OPTIONS = {}

# The 17 playable maps. Each knight gets an entity ID from AABB980 to AABB989.
# (A save remembers dead characters; a new ID block gives players of the 990 builds living knights.)
MAPS = {f"m{a}_{b:02}_00_00": a * 100000 + b * 10000 + 980 for a, b in (
    (10, 0), (10, 1), (10, 2), (11, 0), (12, 0), (12, 1), (13, 0), (13, 1), (13, 2),
    (14, 0), (14, 1), (15, 0), (15, 1), (16, 0), (17, 0), (18, 0), (18, 1))}
# DSR ships two Darkroot MSBs; event and script files keep the _00 name.
MSB_STEMS = {"m12_00_00_00": ("m12_00_00_01", "m12_00_00_00")}
THINK_ID, NPC_ID, CHARA_ID, HP = 6540, 6100, 2025, 31337
MAX_KNIGHTS = 10   # per map; lower it if a map stutters or crashes
SPACING = 60.0     # add a knight until every populated area is within this many metres of one
KNIGHTS_FILE = "repatched_knights.txt"
KNIGHTS = []
POINTS_FILE = "repatched_map_points.txt"  # tells the DLL which map the player is in
POINTS = []
PARAMS = "param/GameParam/GameParam.parambnd.dcx"


def vanilla(rel: str) -> Path:
    """Back up once, then always read the vanilla copy, so reruns don't stack edits."""
    saved, live = BACKUP / rel, GAME / rel
    if not saved.exists():
        saved.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(live, saved)
    return saved


def configure(game_exe, preset="Black Knight", ai="Solaire (Default)", hp=0,
              infinite_hp=True, damage=1.0, one_shot=False):
    global GAME, BACKUP
    exe = Path(game_exe).resolve()
    if exe.name.lower() != "darksoulsremastered.exe" or not exe.is_file():
        raise ValueError("Select DarkSoulsRemastered.exe first.")
    GAME = exe.parent
    BACKUP = GAME / "backup_vanilla"
    OPTIONS.update(preset=preset, ai=ai, hp=int(hp), infinite_hp=bool(infinite_hp),
                   damage=float(damage), one_shot=bool(one_shot))
    POINTS.clear()
    KNIGHTS.clear()


def restore():
    (GAME / CONFIG_FILE).unlink(missing_ok=True)
    (GAME / POINTS_FILE).unlink(missing_ok=True)
    (GAME / KNIGHTS_FILE).unlink(missing_ok=True)
    for saved in BACKUP.rglob("*"):
        if saved.is_file():
            shutil.copy2(saved, GAME / saved.relative_to(BACKUP))
            print("restored", saved.relative_to(BACKUP))


def item_ids(names):
    found = {}
    for entry in Binder.from_path(GAME / "msg/ENGLISH/item.msgbnd.dcx").entries:
        for text_id, text in FMG.from_bytes(entry.get_uncompressed_data()).entries.items():
            if text in names:
                found[text] = min(text_id, found.get(text, text_id))
    missing = set(names) - set(found)
    if missing:
        sys.exit(f"Item names not found in item.msgbnd: {missing}")
    return found


def free_id(param, wanted):
    row = wanted
    while row in param.rows:
        row += 1
    if row != wanted:
        print(f"NOTE: {param.param_type} row {wanted} already exists in vanilla; using {row} instead")
    return row


def all_msbs():
    for path in sorted((GAME / "map/MapStudio").glob("*.msb")):
        rel = path.relative_to(GAME).as_posix()
        yield path.stem, MSB.from_path(BACKUP / rel if (BACKUP / rel).exists() else path)


def find_solaire():
    for path in sorted((GAME / "map/MapStudio").glob("*.msb")):
        rel = path.relative_to(GAME).as_posix()
        source = BACKUP / rel if (BACKUP / rel).exists() else path
        for c in MSB.from_path(source).characters:
            if c.ai_id == THINK_ID:
                print(f"Template: {c.name} in {path.stem} (NpcParam {c.character_id}, CharaInit {c.player_id})")
                return c
    sys.exit(f"No character with think ID {THINK_ID} found in any MSB.")


def ai_think_id(npcs):
    wanted = AIS[OPTIONS["ai"]][0]
    if wanted is None:
        return THINK_ID
    names = {}
    for entry in Binder.from_path(GAME / "msg/ENGLISH/item.msgbnd.dcx").entries:
        if "NPC" in entry.name:
            names.update(FMG.from_bytes(entry.get_uncompressed_data()).entries)
    found = [c.ai_id for _, msb in all_msbs() for c in msb.characters
             if c.model and c.model.name == "c0000" and c.character_id in npcs.rows
             and wanted in (names.get(npcs[c.character_id].NameID) or "")]
    if not found:
        raise ValueError(f"Could not find {wanted}'s AI in your game files. Choose Solaire.")
    return min(found)


def stronger_weapon(weapons, weapon_id):
    """A private copy of the weapon with scaled attack, so the player's weapons are untouched."""
    base = weapon_id if weapon_id in weapons.rows else weapon_id - weapon_id % 100
    row = weapons[base].copy()
    mult = OPTIONS["damage"]
    for field in ("BasePhysicalDamage", "BaseMagicDamage", "BaseFireDamage", "BaseLightningDamage"):
        setattr(row, field, min(30000, round(getattr(row, field) * mult)))
    for field in ("StrengthScaling", "DexterityScaling", "IntelligenceScaling", "FaithScaling"):
        setattr(row, field, getattr(row, field) * mult)
    if OPTIONS["one_shot"]:
        row.BasePhysicalDamage = 30000
    new_id = 9900000
    while new_id in weapons.rows:
        new_id += 100
    weapons[new_id] = row
    return new_id


def patch_params(solaire):
    bnd = GameParamBND.from_path(vanilla(PARAMS))
    npcs, players = bnd.params["NpcParam"], bnd.params["CharaInitParam"]
    weapons, armor = bnd.params["EquipParamWeapon"], bnd.params["EquipParamProtector"]
    think_id = ai_think_id(npcs)
    think = bnd.params["NpcThinkParam"][think_id]

    npc_id, chara_id = free_id(npcs, NPC_ID), free_id(players, CHARA_ID)
    npc = npcs[solaire.character_id].copy()
    npc.DisableRespawnOnRest = False
    npc.TeamType = 2  # White Phantom
    npc.SoulReward = 0
    npcs[npc_id] = npc

    chara = players[solaire.player_id].copy()
    gear = PRESETS[OPTIONS["preset"]]
    if gear:
        ids = item_ids(set(gear.values()))
        for field, name in gear.items():
            table = weapons if "Weapon" in field else armor
            if ids[name] not in table.rows:
                raise ValueError(f"{name} is not in the equip params.")
            setattr(chara, field, ids[name])
    chara.Strength = chara.Dexterity = chara.Endurance = 99  # wield and wear anything
    if OPTIONS["damage"] != 1.0 or OPTIONS["one_shot"]:
        chara.RightHandWeapon1 = stronger_weapon(weapons, chara.RightHandWeapon1)
    players[chara_id] = chara

    bnd.write(GAME / PARAMS)
    return npc_id, chara_id, think_id, {(think.BattleID, "battle"), (think.LogicID, "logic")}


def lua_binder(path):
    bnd = Binder.from_path(path)
    info_entry, gnl_entry = bnd.find_entry_by_id(1000001), bnd.find_entry_by_id(1000000)
    info = LuaInfo.from_bytes(info_entry.get_uncompressed_data())
    gnl = LuaGNL.from_bytes(gnl_entry.get_uncompressed_data())
    return bnd, info_entry, gnl_entry, info, gnl


def patch_ai(map_name, wanted):
    """Copy Solaire's goal scripts into this map's luabnd if it (and aiCommon) lack them."""
    rel = f"script/{map_name}.luabnd.dcx"
    bnd, info_entry, gnl_entry, info, gnl = lua_binder(vanilla(rel))
    common = {e.name for e in Binder.from_path(GAME / "script/aiCommon.luabnd.dcx").entries}
    changed = False
    for goal_id, kind in sorted(wanted):
        script = f"{goal_id:06d}_{kind}.lua"
        if script in common or any(e.name == script for e in bnd.entries):
            print(f"  {map_name}: {script} already available")
            continue
        for live in sorted((GAME / "script").glob("*.luabnd.dcx")):
            saved = BACKUP / live.relative_to(GAME)
            source = saved if saved.exists() else live
            donor = Binder.from_path(source)
            entry = next((e for e in donor.entries if e.name == script), None)
            if entry is None:
                continue
            _, _, _, d_info, d_gnl = lua_binder(source)
            new = entry.copy()
            new.entry_id = max((e.entry_id for e in bnd.entries if e.entry_id < 1000000), default=999) + 1
            bnd.add_entry(new)
            info.goals += [g for g in d_info.goals if g.goal_id == goal_id and g.goal_type.value == kind]
            gnl.names += [n for n in d_gnl.names if str(goal_id) in n and n not in gnl.names]
            print(f"  {map_name}: copied {script} from {live.name}")
            changed = True
            break
        else:
            print(f"  WARNING: {script} not found in any luabnd (fine only if the game has it built in)")
    if changed:
        info_entry.set_from_binary_file(info)
        gnl_entry.set_from_binary_file(gnl)
        bnd.write(GAME / rel)


def dist(a, b):
    return sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5


def find_anchors(msb):
    """Bonfires first, then the populated spots farthest from any knight so far."""
    def xyz(part):
        return (float(part.translate.x), float(part.translate.y), float(part.translate.z))

    anchors = []
    for o in msb.objects:
        if o.model and o.model.name.startswith("o0200"):  # bonfire
            p = xyz(o)
            if all(dist(p, q) > 20 for q in anchors):
                anchors.append((p[0] + 1.5, p[1], p[2]))
    enemies = [xyz(c) for c in msb.characters if c.model and c.model.name not in ("c0000", "c1000")]
    # Ignore stragglers parked far outside the playable area.
    populated = [p for p in enemies if sum(dist(p, q) < 25 for q in enemies) >= 3]
    if not anchors:
        anchors.append(xyz(msb.player_starts[0]))
    while populated and len(anchors) < MAX_KNIGHTS:
        far = max(populated, key=lambda p: min(dist(p, q) for q in anchors))
        if min(dist(far, q) for q in anchors) <= SPACING:
            break
        anchors.append((far[0] + 0.8, far[1], far[2]))
    return anchors[:MAX_KNIGHTS]


def patch_msb(stem, map_name, base_id, npc_id, chara_id, think_id):
    rel = f"map/MapStudio/{stem}.msb"
    msb = MSB.from_path(vanilla(rel))
    if not msb.player_starts:
        raise ValueError("no player start")
    everyone = list(msb.characters)
    if not everyone:
        raise ValueError("no character to clone")
    for part in (*everyone, *msb.objects, *msb.player_starts):  # vanilla positions only
        t = part.translate
        POINTS.append(f"{base_id // 10000} {t.x:.1f} {t.y:.1f} {t.z:.1f}")

    used = {c.entity_id for c in everyone}
    free = [i for i in range(base_id, base_id + 10) if i not in used]
    humans = [c for c in everyone if c.model and c.model.name == "c0000"]
    placed = []
    for entity_id, anchor in zip(free, find_anchors(msb)):
        host = min(humans or everyone, key=lambda c: dist(
            (c.translate.x, c.translate.y, c.translate.z), anchor))
        knight = host.copy()
        if not humans:
            knight.model = msb.auto_character_model("c0000")
        knight.name = f"c0000_{9000 + entity_id % 1000}"
        knight.entity_id = entity_id
        knight.ai_id, knight.character_id, knight.player_id = think_id, npc_id, chara_id
        knight.talk_id = knight.platoon_id = 0
        knight.patrol_type = 0
        knight.patrol_regions = []
        knight.default_animation = knight.damage_animation = -1
        knight.translate = type(knight.translate)((anchor[0], anchor[1] + 0.2, anchor[2]))
        knight.rotate = msb.player_starts[0].rotate
        knight.draw_parent = None
        knight.draw_groups = type(knight.draw_groups).all_on()
        knight.display_groups = type(knight.display_groups).all_on()
        msb.characters.append(knight)
        placed.append((entity_id, anchor))
    msb.write(GAME / rel)
    print(f"  {stem}: {len(placed)} knights")
    for entity_id, (x, y, z) in placed:
        print(f"      {entity_id}  {x:8.1f} {y:8.1f} {z:8.1f}")
    return placed


def patch_events(map_name, entity_ids):
    rel = f"event/{map_name}.emevd.dcx"
    emevd = EMEVD.from_path(vanilla(rel))
    lines = "".join(f"    SetTeamType({i}, TeamType.WhitePhantom)\n" for i in entity_ids)
    ours = EMEVD.from_evs_string(
        "from soulstruct.darksouls1r.events import *\n\n"
        'def Constructor():\n    """0: Event 0"""\n' + lines, map_name=map_name)
    emevd.events[0].instructions += ours.events[0].instructions
    emevd.write(GAME / rel)


def patch_map(map_name, entity_id, npc_id, chara_id, think_id, goals):
    stems = [s for s in MSB_STEMS.get(map_name, (map_name,)) if (GAME / f"map/MapStudio/{s}.msb").exists()]
    event = f"event/{map_name}.emevd.dcx"
    script = f"script/{map_name}.luabnd.dcx"
    if not stems or not (GAME / event).exists():
        raise ValueError("MSB or EMEVD missing")
    touched = [f"map/MapStudio/{s}.msb" for s in stems] + [event, script]
    try:
        placed = {}
        for stem in stems:
            placed.update(patch_msb(stem, map_name, entity_id, npc_id, chara_id, think_id))
        patch_events(map_name, sorted(placed))
        KNIGHTS.extend(f"{i} {x:.1f} {y:.1f} {z:.1f}" for i, (x, y, z) in sorted(placed.items()))
        if (GAME / script).exists():
            patch_ai(map_name, goals)
        else:
            print(f"  WARNING: {script} missing; the knight may not fight here")
    except BaseException:
        for rel in touched:  # never leave a map half patched
            if (BACKUP / rel).exists():
                shutil.copy2(BACKUP / rel, GAME / rel)
        raise


def patch():
    """Patches every map. configure() must run first. Returns the list of skipped maps."""
    solaire = find_solaire()
    npc_id, chara_id, think_id, goals = patch_params(solaire)
    done, skipped = [], []
    for map_name, entity_id in MAPS.items():
        try:
            patch_map(map_name, entity_id, npc_id, chara_id, think_id, goals)
            done.append(map_name)
        except Exception as error:
            traceback.print_exc(file=sys.stdout)
            skipped.append(f"{map_name}: {type(error).__name__}: {error}")
    if not done:
        raise ValueError("No map could be patched: " + "; ".join(skipped[:3]))
    (GAME / POINTS_FILE).write_text("\n".join(POINTS) + "\n")
    (GAME / KNIGHTS_FILE).write_text("\n".join(KNIGHTS) + "\n")
    (GAME / CONFIG_FILE).write_text(f"infinite_hp={int(OPTIONS['infinite_hp'])}\nhp={OPTIONS['hp']}\n")
    print(f"Patched {len(done)} of {len(MAPS)} maps.")
    for line in skipped:
        print("SKIPPED", line)
    return skipped


if __name__ == "__main__":
    configure(sys.argv[1] if len(sys.argv) > 1 else "")
    restore() if "--restore" in sys.argv else patch()

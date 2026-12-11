#!/usr/bin/env python3
"""LR-366: the base world of LivelyRealms - European dark fantasy, humans only.

Writes straight into content/ (the base): the setting is no longer a layer, it IS the game. What the
dark world replaces moves to archive/obsolete_mythic/content/<same path> (the mythic antiquity, kept
in the repo, never loaded); the non-human peoples of the old fantasy layer live in archive/races_later/.

The world: one small continent of five lands and five human cultures.
  heartvale  - the crown's heart, elegant courts, vineyards and chivalry      (court_vale)
  highmark   - gothic burgs, dark forests, guilds and prince-bishops         (gothic_burg)
  sunreach   - the rich south: merchant princes, wine, marble and art        (sun_city)
  fenmarch   - harsh Slavic marshes: peat, mist, poverty and old gods        (fen_folk)
  northreach - the harsh North: fjords, longships, the thing and long winters (north_clan)
The first three are one crown (one kingdom, sewn like a single realm); the fens and the North stand
apart. Two faiths: the Church of the Unfading Light (popular, one god and his saints) and the Old Blood
(an unpopular, half-cultish ancient paganism of the fens and the forest). Names and gods are our own:
no names or lore of other games or books (rule LR-292).

The script is idempotent: run it again and nothing changes.

    python tools/content_gen/gen_setting_dark.py          # writes the files
    python tools/content_gen/gen_setting_dark.py --check  # differs from the files? exit 1
"""
import copy, json, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "content"
ARCH = ROOT / "archive" / "obsolete_mythic" / "settings" / "mythic"   # a setting of the mod folder archive/obsolete_mythic
FILES = {}      # path relative to content/ -> json
RU, EN = {}, {}
LOC_FILE = "world_dark.json"


def put(rel, data):
    FILES[rel] = data


def loc(key, ru, en):
    RU[key] = ru
    EN[key] = en


def orig(rel):
    """The file as it was before this script: the archived copy, else the base one."""
    p = ARCH / rel
    if not p.exists():
        p = BASE / rel
    return json.loads(p.read_text(encoding="utf-8"))


def cur(rel):
    return json.loads((BASE / rel).read_text(encoding="utf-8"))


def merge_by_id(old, new):
    """Arrays of objects with an id, merged by id (the data_fs "_merge" rule)."""
    out = [copy.deepcopy(x) for x in old]
    idx = {x.get("id"): i for i, x in enumerate(out) if isinstance(x, dict)}
    for x in new:
        if x.get("id") in idx:
            out[idx[x["id"]]].update(copy.deepcopy(x))
        else:
            out.append(copy.deepcopy(x))
    return out


# --- what leaves the base (archive/obsolete_mythic) --------------------------------------------
ARCHIVE = [
    "species/",                       # the regional peoples and the myth kinds; the new species/ is written below
    "culture/religions/", "culture/government/", "pantheon/liks/",
    "creatures/albasty.json", "creatures/aydahar.json", "creatures/jackal_guard.json", "creatures/kurgan_spirit.json",
    "creatures/nemean_lion.json", "creatures/nereid.json", "creatures/scarab_swarm.json", "creatures/siren.json",
    "creatures/zmey_gorynych.json", "creatures/gorgon.json", "creatures/hydra.json", "creatures/chimera.json",
    "creatures/manticore.json", "creatures/mummy.json", "creatures/harpy.json",
    "culture/rites/wine.json",
    "settings/mythic/", "settings/fantasy/",
    "scenarios_fantasy/",
    "loc/ru/setting_fantasy.json", "loc/en/setting_fantasy.json",
]
KEEP = ["culture/government/_rules.json", "species/README.md"]

# --- the setting -----------------------------------------------------------------------------------
put("settings/dark/setting.json", {
    "_doc": "LR-366: базовый сеттинг — сама content/ (европейское дарк фэнтези, только люди; слой пуст). "
            "Античность в archive/obsolete_mythic, нелюди в archive/races_later. Генератор tools/content_gen/gen_setting_dark.py.",
    "name": "setting.dark.name", "desc": "setting.dark.desc", "order": 1, "default": True, "tech_level": "steel"})
loc("setting.dark.name", "Тёмное средневековье", "Dark Middle Ages")
loc("setting.dark.desc",
    "Один небольшой континент людей: корона трёх земель (изящные дворы, готические бурги, богатый юг), суровые славянские топи и викингский север. "
    "Церковь Неугасимого Света правит душами, Старая кровь шепчет на болотах. Сталь, голод, мор и костры.",
    "One small continent of men: a crown of three lands (graceful courts, gothic burgs, a rich south), harsh Slavic fens and a Viking north. "
    "The Church of the Unfading Light rules the souls, the Old Blood whispers in the marshes. Steel, hunger, plague and pyres.")
loc("setting.tech.steel", "Век: сталь, замки, латы", "Age: steel, castles, plate")

# --- lands (belts) ------------------------------------------------------------------------------------
BELTS = {
    "heartvale": dict(order=1, at=[0, 0], radius_km=24, climate="temperate", map_culture="court_vale", cultures=["court_vale"],
                      layout=[("town", "court_vale"), ("village", "court_vale"), ("village", "court_vale"), ("keep", "court_vale"),
                              ("monastery", "court_vale")],
                      ru=("Сердцедолье", "Сердце короны: виноградники, белые замки, турниры и куртуазные дворы, где улыбка опаснее меча."),
                      en=("the Heartvale", "The heart of the crown: vineyards, white castles, tourneys and courtly halls where a smile cuts deeper than a sword.")),
    "highmark": dict(order=2, at=[0.6, 0.8], radius_km=22, climate="cold", map_culture="gothic_burg", cultures=["gothic_burg"],
                     layout=[("town", "gothic_burg"), ("village", "gothic_burg"), ("village", "gothic_burg"), ("keep", "gothic_burg"),
                             ("monastery", "gothic_burg")],
                     ru=("Верхняя марка", "Готические бурги под шпилями, чёрные леса, цеха, князья-епископы и виселицы на перекрёстках."),
                     en=("the Highmark", "Gothic burgs beneath the spires, black forests, guilds, prince-bishops and gallows at the crossroads.")),
    "sunreach": dict(order=3, at=[-0.2, -0.9], radius_km=22, climate="warm", map_culture="sun_city", cultures=["sun_city"],
                     layout=[("town", "sun_city"), ("town", "sun_city"), ("village", "sun_city"), ("keep", "sun_city")],
                     ru=("Солнечный предел", "Богатый юг короны: мраморные города, торговые князья, вино, фрески и яд в бокале."),
                     en=("the Sunreach", "The rich south of the crown: marble cities, merchant princes, wine, frescoes and poison in the cup.")),
    "fenmarch": dict(order=4, at=[1.4, 0.1], radius_km=22, climate="cold", map_culture="fen_folk", cultures=["fen_folk"],
                     layout=[("village", "fen_folk"), ("village", "fen_folk"), ("village", "fen_folk"), ("bandit_camp", "fen_folk")],
                     ru=("Топи", "Суровые болотистые земли на востоке: торф, туман, гать, нищие сёла и старые боги, которым всё ещё приносят кровь."),
                     en=("the Fenmarch", "Harsh marshlands in the east: peat, mist, log roads, poor villages and old gods who are still given blood.")),
    "northreach": dict(order=5, at=[0.1, 1.7], radius_km=22, climate="cold", map_culture="north_clan", cultures=["north_clan"],
                       layout=[("village", "north_clan"), ("village", "north_clan"), ("village", "north_clan"), ("keep", "north_clan")],
                       ru=("Северный предел", "Фьорды и голые скалы: длинные дома, драккары, тинг, кровная месть и зима на полгода."),
                       en=("the Northreach", "Fjords and bare rock: longhouses, longships, the thing, blood feud and a half-year winter.")),
}
ALL_BELTS = list(BELTS)
HOME = "heartvale"
belts_json = {"_doc": "LR-366: земли континента дарк фэнтези (формат LR-166). Мир маленький: пять земель, у каждой одна культура людей.",
              "home": HOME, "belt_km": 60, "belts": {}}
for bid, b in BELTS.items():
    belts_json["belts"][bid] = {"order": b["order"], "at": b["at"], "radius_km": b["radius_km"], "map_culture": b["map_culture"],
                                "climate": b["climate"], "cultures": b["cultures"],
                                "layout": [{"template": t, "culture": c} for t, c in b["layout"]]}
    loc("world.belt.%s.name" % bid, b["ru"][0], b["en"][0])
    loc("world.belt.%s.desc" % bid, b["ru"][1], b["en"][1])
    loc("belt.%s.name" % bid, b["ru"][0], b["en"][0])
put("world/belts.json", belts_json)

# --- the one people: humans ------------------------------------------------------------------------
CULTURE_IDS = ["court_vale", "gothic_burg", "sun_city", "fen_folk", "north_clan"]
human = orig("species/human.json")
human.update({"id": "human", "desc": "species.human.desc", "settlement_tag": "human", "region": ALL_BELTS,
              "culture_default": "court_vale", "settles": True})
human.pop("base", None)
human.pop("kin", None)
human["_doc"] = "LR-366: люди — пока единственный народ мира (остальные расы в archive/races_later)."
if "life" in human:
    human["life"]["interbreed"] = {}
human["relations_bias"] = {}
put("species/human.json", human)
loc("species.human.desc", "Люди: пахари, ремесленники, рыцари, купцы и нищие. Живут недолго и трудно, но их много и они всюду.",
    "Men: ploughmen, craftsmen, knights, merchants and beggars. They live short and hard lives, but they are many and everywhere.")
put("species/settle.json", {
    "_doc": "LR-366: состав поселений дарк фэнтези (формат content/species/settle.json): только люди, культура по шаблону.",
    "default_race": "human", "map": {"culture": "court_vale", "kind": "village"},
    "realm_templates": {"village": {"culture": "court_vale"}, "town": {"culture": "court_vale"}, "keep": {"culture": "court_vale"},
                        "monastery": {"culture": "court_vale"}, "bandit_camp": {"culture": "fen_folk"}},
    "kin_child": "father"})
MIG_CULT = {"slav_village": "fen_folk", "celtic_grove": "fen_folk", "north_folk": "north_clan", "jotun_hold": "north_clan",
            "polis_hellene": "sun_city", "isle_sailor": "sun_city", "port_kobal": "sun_city", "pastoral_hills": "court_vale",
            "steppe_clan": "fen_folk", "steppe_rider": "fen_folk", "nile_priest": "sun_city",
            "crown_village": "court_vale", "free_city": "gothic_burg", "outlaw_band": "fen_folk", "warden_lodge": "gothic_burg"}
put("species/migrate.json", {"_doc": "LR-366: старые сейвы: все народы → люди, античные и фэнтезийные культуры → ближайшие культуры дарк фэнтези.",
                             "races": {}, "cultures": MIG_CULT, "faiths": {}, "default_race_by_culture": {"*": "human"}})

# --- cultures ------------------------------------------------------------------------------------------
INTIMACY = {"adults_only": True, "min_age_years": 18}
NAMES = {
    "court_vale": (["Amaury", "Baudouin", "Gaspard", "Thibaut", "Renaud", "Aymeric", "Enguerrand", "Lothaire", "Fulbert", "Jehan", "Guiscard", "Odon"],
                   ["Alienor", "Blanche", "Clemence", "Isabeau", "Margot", "Aude", "Ermengarde", "Heloise", "Jehanne", "Perrine", "Sibylle", "Yolaine"],
                   ["Belcourt", "Valrose", "Montclair", "Rocheblanche", "Fontvive", "Clairval", "Beaugrange", "Lisbourg"]),
    "gothic_burg": (["Konrad", "Ulrich", "Wolfram", "Dietrich", "Gottfried", "Lutger", "Eckhart", "Hartmut", "Reinmar", "Volkmar", "Bertolt", "Anselm"],
                    ["Adelheid", "Gertrud", "Hildegard", "Kunigunde", "Mechthild", "Irmgard", "Walburga", "Richenza", "Ottilie", "Gisela", "Hedwig", "Liutgard"],
                    ["Rabenfels", "Dornwald", "Kaltbrunn", "Grauhafen", "Totenfurt", "Schwarzach", "Eulenstein", "Galgenberg"]),
    "sun_city": (["Lorenzo", "Matteo", "Giacomo", "Ottavio", "Raffaele", "Cosimo", "Baldassare", "Ercole", "Fabrizio", "Ludovico", "Niccolo", "Tiberio"],
                 ["Bianca", "Lucrezia", "Fiammetta", "Isotta", "Ginevra", "Beatrice", "Caterina", "Ippolita", "Maddalena", "Orsola", "Simonetta", "Violante"],
                 ["Vallaurea", "Portofiamma", "Castelsole", "Montedoro", "Rivalba", "Belsogno", "Torrechiara", "Acquaviva"]),
    "fen_folk": (["Bogdan", "Radko", "Stoyan", "Miroslav", "Vratislav", "Dobromil", "Zhelislav", "Lyuben", "Tverd", "Goran", "Ostromir", "Vyshata"],
                 ["Zlata", "Milava", "Dobrava", "Lyudmila", "Vesna", "Radmila", "Snezhana", "Bozhena", "Zhdana", "Goritsa", "Yarina", "Velena"],
                 ["Gnilovod", "Chernotop", "Mokrets", "Tryasinka", "Gatchino", "Volchya Gat", "Kamysh", "Vyazkoe"]),
    "north_clan": (["Halvard", "Sigurd", "Thorvald", "Eyvind", "Ragnvald", "Ketil", "Ulfar", "Hrolf", "Orm", "Bjarni", "Asgeir", "Grim"],
                   ["Astrid", "Gudrun", "Ingrid", "Sigrid", "Thora", "Ragnhild", "Hallgerd", "Freydis", "Aslaug", "Bergljot", "Solveig", "Yrsa"],
                   ["Kaldvik", "Ravnsund", "Skjoldfjord", "Hvitnes", "Ormsvag", "Isholm", "Bergvik", "Stormhavn"]),
}
RU_NAMES = {
    "Amaury": "Амори", "Baudouin": "Бодуэн", "Gaspard": "Гаспар", "Thibaut": "Тибо", "Renaud": "Рено", "Aymeric": "Эмерик",
    "Enguerrand": "Энгерран", "Lothaire": "Лотер", "Fulbert": "Фульбер", "Jehan": "Жеан", "Guiscard": "Гискар", "Odon": "Одон",
    "Alienor": "Алиенора", "Blanche": "Бланка", "Clemence": "Клеманс", "Isabeau": "Изабо", "Margot": "Марго", "Aude": "Ода",
    "Ermengarde": "Эрменгарда", "Heloise": "Элоиза", "Jehanne": "Жеанна", "Perrine": "Перрина", "Sibylle": "Сибилла", "Yolaine": "Иоланта",
    "Konrad": "Конрад", "Ulrich": "Ульрих", "Wolfram": "Вольфрам", "Dietrich": "Дитрих", "Gottfried": "Готфрид", "Lutger": "Лютгер",
    "Eckhart": "Экхарт", "Hartmut": "Хартмут", "Reinmar": "Реймар", "Volkmar": "Фолькмар", "Bertolt": "Бертольд", "Anselm": "Ансельм",
    "Adelheid": "Адельгейда", "Gertrud": "Гертруда", "Hildegard": "Хильдегарда", "Kunigunde": "Кунигунда", "Mechthild": "Мехтильда",
    "Irmgard": "Ирмгарда", "Walburga": "Вальбурга", "Richenza": "Рихенца", "Ottilie": "Оттилия", "Gisela": "Гизела", "Hedwig": "Ядвига",
    "Liutgard": "Лиутгарда",
    "Lorenzo": "Лоренцо", "Matteo": "Маттео", "Giacomo": "Джакомо", "Ottavio": "Оттавио", "Raffaele": "Раффаэле", "Cosimo": "Козимо",
    "Baldassare": "Бальдассаре", "Ercole": "Эрколе", "Fabrizio": "Фабрицио", "Ludovico": "Лодовико", "Niccolo": "Никколо", "Tiberio": "Тиберио",
    "Bianca": "Бьянка", "Lucrezia": "Лукреция", "Fiammetta": "Фьяметта", "Isotta": "Изотта", "Ginevra": "Джиневра", "Beatrice": "Беатриче",
    "Caterina": "Катерина", "Ippolita": "Ипполита", "Maddalena": "Маддалена", "Orsola": "Орсола", "Simonetta": "Симонетта", "Violante": "Виоланта",
    "Bogdan": "Богдан", "Radko": "Радко", "Stoyan": "Стоян", "Miroslav": "Мирослав", "Vratislav": "Вратислав", "Dobromil": "Добромил",
    "Zhelislav": "Желислав", "Lyuben": "Любен", "Tverd": "Твердь", "Goran": "Горан", "Ostromir": "Остромир", "Vyshata": "Вышата",
    "Zlata": "Злата", "Milava": "Милава", "Dobrava": "Добрава", "Lyudmila": "Людмила", "Vesna": "Весна", "Radmila": "Радмила",
    "Snezhana": "Снежана", "Bozhena": "Божена", "Zhdana": "Ждана", "Goritsa": "Горица", "Yarina": "Ярина", "Velena": "Велена",
    "Halvard": "Хальвард", "Sigurd": "Сигурд", "Thorvald": "Торвальд", "Eyvind": "Эйвинд", "Ragnvald": "Рагнвальд", "Ketil": "Кетиль",
    "Ulfar": "Ульфар", "Hrolf": "Хрольв", "Orm": "Орм", "Bjarni": "Бьярни", "Asgeir": "Асгейр", "Grim": "Грим",
    "Astrid": "Астрид", "Gudrun": "Гудрун", "Ingrid": "Ингрид", "Sigrid": "Сигрид", "Thora": "Тора", "Ragnhild": "Рагнхильд",
    "Hallgerd": "Халльгерд", "Freydis": "Фрейдис", "Aslaug": "Аслауг", "Bergljot": "Бергльот", "Solveig": "Сольвейг", "Yrsa": "Ирса",
}
H = lambda d: {"human": 1.0}
CULTURES = {
    "court_vale": dict(belt="heartvale", names="court_vale", speech="eloquent", build_style="chateau", faith="lumen_church",
        values={"honor": 0.6, "order": 0.4, "piety": 0.35, "tradition": 0.3, "martial": 0.3, "wealth": 0.2, "freedom": -0.2},
        traditions=["daily_prayer", "tourney", "festive_gatherings", "wedding_customs", "oath_keeping", "hospitality"],
        rites={"coming_of_age": "temple_naming", "marriage": "hearth_wedding", "burial": "inter"},
        norms={"necromancy": "crime", "witchcraft": "crime", "heresy": "crime", "theft": "crime", "trespass": "crime", "poaching": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="crime", divorce="forbidden", dowry=True),
        teach=["fire", "water", "earth", "air", "light", "life"], forbid=["death", "blood", "shadow"],
        food=["bread", "wine", "cheese", "meat", "apples"], gov="crown",
        ru=("дол короны", "Сердце королевства: сеньор в белом замке, крепостные на барщине, приход Неугасимого, турниры и куртуазная любовь, за которую платят головой."),
        en=("the crown's vale", "The heart of the kingdom: a seigneur in a white castle, serfs at corvee, a parish of the Unfading, tourneys and courtly love paid for with heads.")),
    "gothic_burg": dict(belt="highmark", names="gothic_burg", speech="blunt", build_style="gothic", faith="lumen_church",
        values={"order": 0.6, "piety": 0.5, "craft": 0.5, "tradition": 0.3, "wealth": 0.2, "freedom": -0.3, "hospitality": -0.2},
        traditions=["guild_charter", "craft_pride", "daily_prayer", "oath_keeping", "festive_gatherings"],
        rites={"coming_of_age": "temple_naming", "marriage": "oath_binding", "burial": "inter"},
        norms={"necromancy": "crime", "witchcraft": "crime", "heresy": "crime", "theft": "crime", "trespass": "crime", "vagrancy": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="crime", divorce="forbidden", dowry=True),
        teach=["fire", "earth", "metal", "light"], forbid=["death", "blood", "shadow"],
        food=["bread", "ale", "sausage", "cabbage", "meat"], gov="crown",
        ru=("готический бург", "Каменные бурги под шпилями соборов: цеха, хартии, князь-епископ, колесо на площади и чёрный лес за стеной, куда ночью не ходят."),
        en=("gothic burg", "Stone burgs under cathedral spires: guilds, charters, a prince-bishop, the wheel on the square and the black forest beyond the wall where no one goes at night.")),
    "sun_city": dict(belt="sunreach", names="sun_city", speech="eloquent", build_style="palazzo", faith="lumen_church",
        values={"wealth": 0.7, "learning": 0.5, "craft": 0.4, "honor": 0.3, "freedom": 0.3, "piety": 0.1, "tradition": -0.1},
        traditions=["guild_charter", "haggling", "festive_gatherings", "craft_pride", "daily_prayer"],
        rites={"coming_of_age": "temple_naming", "marriage": "oath_binding", "burial": "entomb"},
        norms={"necromancy": "crime", "witchcraft": "frowned", "heresy": "frowned", "theft": "crime", "poisoning": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="frowned", divorce="frowned", dowry=True),
        teach=["fire", "water", "earth", "air", "light", "metal", "life"], forbid=["death", "blood"],
        food=["bread", "wine", "cheese", "fish", "olives"], gov="signoria",
        ru=("солнечный город", "Богатые города юга: торговые дома, банкиры и кондотьеры, мрамор, фрески, карнавал — и яд, кинжал и долг, которые решают больше закона."),
        en=("sun city", "The rich cities of the south: merchant houses, bankers and condottieri, marble, frescoes, carnival - and poison, dagger and debt that decide more than law.")),
    "fen_folk": dict(belt="fenmarch", names="fen_folk", speech="plain", build_style="izba", faith="old_blood",
        values={"kinship": 0.6, "tradition": 0.5, "nature": 0.4, "hospitality": 0.3, "freedom": 0.2, "wealth": -0.2, "order": -0.2},
        traditions=["ancestor_rites", "spring_offerings", "omen_reading", "storytelling", "hospitality", "blood_feud"],
        rites={"coming_of_age": "naming_under_tree", "marriage": "handfasting", "burial": "barrow"},
        norms={"necromancy": "frowned", "witchcraft": "allowed", "theft": "crime", "inhospitality": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="frowned", divorce="frowned", bride_price=True),
        teach=["life", "water", "earth", "shadow"], forbid=["light"],
        food=["bread", "fish", "mushrooms", "berries", "kvass"], gov="fen_elders",
        ru=("болотный люд", "Сёла на гатях среди трясин: торф, рыба, лыко и вечная сырость. Церковь сюда почти не доходит, а старые боги ещё берут своё — кровью."),
        en=("fen folk", "Villages on log roads among the bogs: peat, fish, bast and endless damp. The Church barely reaches here, and the old gods still take their due - in blood.")),
    "north_clan": dict(belt="northreach", names="north_clan", speech="rough", build_style="longhouse", faith="lumen_church",
        values={"martial": 0.6, "honor": 0.5, "kinship": 0.5, "freedom": 0.4, "tradition": 0.3, "piety": -0.1},
        traditions=["raiding", "blood_feud", "oath_keeping", "storytelling", "ancestor_rites", "hunt_honour"],
        rites={"coming_of_age": "first_blood", "marriage": "bride_price", "burial": "burn"},
        norms={"oathbreaking": "crime", "raiding": "honored", "theft": "crime", "witchcraft": "frowned", "necromancy": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="crime", divorce="allowed", bride_price=True),
        teach=["air", "water", "fire", "earth"], forbid=["death"],
        food=["fish", "meat", "ale", "bread", "dried_meat"], gov="thing",
        ru=("северный род", "Длинные дома у фьордов: ярл и тинг, драккары по весне, кровная месть и крест поверх старых оберегов — крестили их недавно и мечом."),
        en=("north clan", "Longhouses by the fjords: a jarl and the thing, longships in spring, blood feud and a cross over the old charms - they were baptised lately, and by the sword.")),
}
for cid, c in CULTURES.items():
    m, f, places = NAMES[c["names"]]
    j = {"id": cid, "species": "human", "belt": c["belt"], "names": {"m": m, "f": f}, "speech": c["speech"],
         "build_style": c["build_style"], "teach_aspects": c["teach"], "forbid_aspects": c["forbid"], "norms": c["norms"],
         "intimacy": c["intimacy"], "peoples": {"default": {"human": 1.0}}, "welcome": {"human": 1.0}, "welcome_other": 0.3,
         "faith": c["faith"], "values": c["values"], "traditions": c["traditions"], "rites": c["rites"],
         "food": {"likes": c["food"], "avoids": []}, "place_names": places,
         "_doc": "LR-366: " + c["ru"][1], "desc": "culture.%s.desc" % cid}
    put("species/cultures/%s.json" % cid, j)
    loc("culture.%s.name" % cid, c["ru"][0], c["en"][0])
    loc("culture.%s.desc" % cid, c["ru"][1], c["en"][1])
    for n in m + f:
        RU["name." + n] = RU_NAMES[n]
        EN["name." + n] = n


# --- faiths and gods ---------------------------------------------------------------------------------
def god(gid, power, also, ch, loves, hates, wants, epi, ru, en, rivals=(), allies=(), phase=1):
    keys = ["wrath", "mercy", "pride", "jealousy", "generosity", "cunning", "aloof"]
    return dict(id=gid, power=power, also=list(also), character=dict(zip(keys, ch)), loves=list(loves), hates=list(hates),
                wants=list(wants), epithets=[epi[0]], rivals=list(rivals), allies=list(allies), phase=phase, _ru=ru, _en=en, _epi=epi)


GODS = {
    # the Church: the One and two saints (the Church calls them saints, the pantheon module sees them as faces)
    "heartvale": [
        god("unfading", "sun", ["fate"], [0.6, 0.4, 0.8, 0.9, 0.4, 0.1, 0.6], ["prayed", "rite", "fasted", "judged"], ["necromancy", "used_magic", "lied"],
            ["candle", "bread"], ("light", "Неугасимый Свет", "the Unfading Light"), "Неугасимый", "the Unfading", allies=["saint_ilva", "saint_brannoc"],
            rivals=["vyrna", "rogach", "groman"]),
        god("saint_ilva", "healing", ["hearth"], [0.1, 0.9, 0.2, 0.2, 0.9, 0.1, 0.3], ["helped", "gave_food", "wedding"], ["attacked"],
            ["bread", "candle"], ("merciful", "Милосердная", "the Merciful"), "святая Ильва", "Saint Ilva", allies=["unfading"]),
        god("saint_brannoc", "vengeance", ["war"], [0.9, 0.2, 0.7, 0.5, 0.2, 0.3, 0.5], ["judged", "oath", "duel"], ["lied", "stole", "used_magic"],
            ["candle", "iron_bar"], ("inquisitor", "Карающий", "the Chastiser"), "святой Бранок", "Saint Brannoc", allies=["unfading"]),
    ],
    # the Old Blood: the gods of the bog, the beast and the storm, fed in secret
    "fenmarch": [
        god("vyrna", "underworld", ["fate", "harvest", "love"], [0.6, 0.3, 0.5, 0.7, 0.4, 0.7, 0.7], ["buried", "rite", "gave_food"], ["prayed_to_rival"],
            ["bread", "honey", "meat"], ("bogmother", "Мать-трясина", "the Bog Mother"), "Вырна", "Vyrna", allies=["rogach"], rivals=["unfading"]),
        god("rogach", "wild", ["moon_hunt"], [0.7, 0.3, 0.6, 0.4, 0.4, 0.6, 0.6], ["good_hunt", "rite"], ["woodcutting"],
            ["meat", "honey"], ("horned", "Рогатый", "the Horned"), "Рогач", "Rogach", allies=["vyrna"], rivals=["unfading"]),
        god("groman", "sky_storm", ["war", "sea"], [0.8, 0.2, 0.7, 0.5, 0.4, 0.3, 0.5], ["oath", "duel", "rite"], ["lied", "surrendered"],
            ["meat", "ale"], ("thunderer", "Громовик", "the Thunderer"), "Громан", "Groman", rivals=["unfading"]),
    ],
}
FAITHS = {
    "lumen_church": dict(power="sun", kind="pantheon", liks={"*": ["unfading", "saint_ilva", "saint_brannoc"]},
        values={"order": 0.5, "piety": 0.6, "honor": 0.2, "tradition": 0.4},
        rites={"prayed": 0.04, "rite": 0.06, "fasted": 0.05, "wedding": 0.05, "buried": 0.05, "helped": 0.02, "gave_food": 0.01, "judged": 0.02},
        sins={"stole": 0.05, "lied": 0.03, "necromancy": 0.4, "used_magic": 0.08, "attacked": 0.02, "adultery": 0.06},
        days=[("candlemass", 10), ("lightday", 140), ("harvesthome", 205), ("dayofashes", 320)], burial="inter", clergy="priest",
        sacred=["shrine"], magic={"blessed": ["light"], "forbidden": ["death", "blood", "shadow", "life"]}, zeal=0.7, tolerance=0.15,
        goals={"pray": 0.12},
        doctrines={"violence": "just_war", "cruelty": "stern_justice", "wealth": "shared_bread", "truth": "truth_sacred",
                   "strangers": "own_kind_first", "pride": "humility", "vengeance": "vengeance_duty", "flesh": "temperance", "dead": "honor_the_dead"},
        ru=("Церковь Неугасимого Света", "Единый бог и его святые: колокол к заутрене, десятина, исповедь, пост и посты на дорогах. Ведовство и старые боги — ересь, за ересь — костёр.",
            {"candlemass": "Свечное бдение", "lightday": "День Света", "harvesthome": "Благодарение жатвы", "dayofashes": "День пепла"}),
        en=("the Church of the Unfading Light", "One god and his saints: the bell for matins, the tithe, confession, fasting and roadside shrines. Witchcraft and the old gods are heresy, and heresy is the pyre.",
            {"candlemass": "the Candle Vigil", "lightday": "Lightday", "harvesthome": "Harvest Thanksgiving", "dayofashes": "the Day of Ashes"})),
    "old_blood": dict(power="underworld", kind="cult", liks={"*": ["vyrna", "rogach", "groman"]},
        values={"kinship": 0.4, "tradition": 0.5, "nature": 0.5, "freedom": 0.2},
        rites={"rite": 0.07, "buried": 0.05, "good_hunt": 0.03, "gave_food": 0.02, "told_stories": 0.02},
        sins={"woodcutting": 0.02, "prayed_to_rival": 0.05, "lied": 0.02},
        days=[("kupala", 120), ("blood_harvest", 200), ("deadnight", 300), ("thaw", 30)], burial="barrow", clergy="witch",
        sacred=["shrine"], magic={"blessed": ["life", "blood", "shadow", "water"], "forbidden": ["light"]}, zeal=0.35, tolerance=0.5,
        goals={"pray": 0.05},
        doctrines={"violence": "just_war", "cruelty": "pain_purifies", "wealth": "honest_gain", "truth": "cunning_honored",
                   "strangers": "own_kind_first", "pride": "pride_of_blood", "vengeance": "vengeance_duty", "flesh": "revelry", "dead": "speak_with_dead"},
        ru=("Старая кровь", "Древняя вера болот и чащ: Мать-трясина, Рогатый и Громовик. Её держат тайно — ведуньи, ночные костры и кровь на камне. Церковь зовёт это бесовством.",
            {"thaw": "Проводы зимы", "kupala": "Купальская ночь", "blood_harvest": "Кровавые дожинки", "deadnight": "Навья ночь"}),
        en=("the Old Blood", "The ancient faith of bog and thicket: the Bog Mother, the Horned and the Thunderer. It is kept in secret - wise women, night fires and blood on a stone. The Church calls it devilry.",
            {"thaw": "Winter's Farewell", "kupala": "Midsummer Night", "blood_harvest": "the Blood Harvest", "deadnight": "the Night of the Dead"})),
}
for fid, f in FAITHS.items():
    j = {"id": fid, "_doc": "LR-366: вера дарк фэнтези (формат content/culture/religions, LR-155/169/297).", "power": f["power"],
         "liks": f["liks"], "kind": f["kind"], "values": f["values"], "rites": f["rites"], "sins": f["sins"],
         "holy_days": [{"id": d, "day": n} for d, n in f["days"]], "burial": f["burial"], "clergy": f["clergy"],
         "sacred": f["sacred"], "magic": f["magic"], "zeal": f["zeal"], "tolerance": f["tolerance"], "goals": f["goals"],
         "doctrines": f["doctrines"]}
    put("culture/religions/%s.json" % fid, j)
    loc("faith.%s.name" % fid, f["ru"][0], f["en"][0])
    loc("faith.%s.desc" % fid, f["ru"][1], f["en"][1])
    for d, _ in f["days"]:
        loc("faith.%s.day.%s.name" % (fid, d), f["ru"][2][d], f["en"][2][d])
for bid, gods in GODS.items():
    out = []
    for g in gods:
        out.append({k: v for k, v in g.items() if not k.startswith("_")})
        loc("god.%s.name" % g["id"], g["_ru"], g["_en"])
        loc("god.%s.epithet.%s.name" % (g["id"], g["_epi"][0]), g["_epi"][1], g["_epi"][2])
    put("pantheon/liks/%s.json" % bid, {"_doc": "LR-366: лики Сил (формат content/pantheon/liks): %s." %
                                        ("Церковь — Единый и святые" if bid == HOME else "Старая кровь"), "belt": bid, "liks": out})

RITES = {"fate": (["vyrna"], ["old_blood"]), "forge": (["groman"], ["old_blood"]), "harvest": (["vyrna"], ["old_blood"]),
         "healing_trance": (["saint_ilva"], ["lumen_church"]), "hearth": (["saint_ilva"], ["lumen_church"]),
         "knowledge": (["unfading"], ["lumen_church"]), "love": (["vyrna"], ["old_blood"]), "moon_hunt": (["rogach"], ["old_blood"]),
         "road": (["saint_brannoc"], ["lumen_church"]), "sea": (["groman"], ["old_blood"]), "sky": (["groman"], ["old_blood"]),
         "sun": (["unfading"], ["lumen_church"]), "underworld": (["vyrna"], ["old_blood"]),
         "war": (["saint_brannoc", "groman"], ["lumen_church", "old_blood"]), "wild": (["rogach"], ["old_blood"])}
for grp, (liks, faiths) in RITES.items():
    j = orig("culture/rites/%s.json" % grp)
    j["liks"], j["faiths"] = liks, faiths
    put("culture/rites/%s.json" % grp, j)
pr = orig("pantheon/rules.json")
pr["belts"] = ALL_BELTS
put("pantheon/rules.json", pr)

# --- government -------------------------------------------------------------------------------------------
GOVS = {
    "crown": dict(belts=["heartvale", "highmark"], default=True, sphere=["fields"], decree=["store", "feast", "militia"], custom={"militia": 3},
                  children="sons", majority=16,
                  orders=dict(rule="king", succession="eldest_son", council="nobles", assembly="none", law_theft="punish", law_murder="exile"),
                  ru=dict(gov_type="сеньор · совет · сход", about="Сеньор держит землю от короны, судит и берёт оброк; совет рыцарей и клира советует, сход крестьян собирают, когда нужны руки.",
                          ruler="Сеньор", council="Совет рыцарей и клира", assembly="Сход", water="колодец", custom="Обычай: ополчение созывает сеньор",
                          offices=["Крепостной", "Староста", "Рыцарь", "Сеньор"], law="Наследует старший сын; вдова или дядя опекают малолетнего до шестнадцати.",
                          funeral="Отпевание в храме и могила у церкви"),
                  en=dict(gov_type="seigneur · council · moot", about="The seigneur holds the land of the crown, judges and takes the dues; a council of knights and clergy advises, the serfs' moot is called when hands are needed.",
                          ruler="Seigneur", council="Council of Knights and Clergy", assembly="Moot", water="well", custom="Custom: the seigneur calls the levy",
                          offices=["Serf", "Reeve", "Knight", "Seigneur"], law="The eldest son inherits; the widow or an uncle guards a minor until sixteen.",
                          funeral="A requiem in the temple and a grave by the church")),
    "signoria": dict(belts=["sunreach"], sphere=["store"], decree=["store", "feast"], custom={"feast": 2}, children="all", majority=18,
                     orders=dict(rule="council", succession="equal_heirs", council="nobles", assembly="free", law_theft="punish", law_murder="blood_price"),
                     ru=dict(gov_type="синьор · совет домов · сход граждан", about="Городом правит синьор из богатейшего дома; совет торговых домов решает пошлины и наёмников, сход граждан кричит на площади.",
                             ruler="Синьор", council="Совет торговых домов", assembly="Сход граждан", water="фонтан", custom="Обычай: наёмников нанимает совет домов",
                             offices=["Горожанин", "Мастер", "Глава дома", "Синьор"], law="Дом наследуют дети поровну по завещанию; дом опекает сирот.",
                             funeral="Мраморная гробница в фамильной капелле"),
                     en=dict(gov_type="signore · council of houses · citizens' assembly", about="A signore of the richest house rules the city; the council of merchant houses sets tolls and hires swords, the citizens shout in the square.",
                             ruler="Signore", council="Council of Houses", assembly="Citizens' Assembly", water="fountain", custom="Custom: the council of houses hires the swords",
                             offices=["Citizen", "Master", "Head of House", "Signore"], law="Children share the house by the will; the house guards its orphans.",
                             funeral="A marble tomb in the family chapel")),
    "fen_elders": dict(belts=["fenmarch"], sphere=["fields", "graze"], decree=["feast", "militia"], custom={"feast": 3}, children="all", majority=16,
                       orders=dict(rule="elders", succession="seniority", council="priests", assembly="heads", law_theft="blood_price", law_murder="feud"),
                       ru=dict(gov_type="староста · ведуньи · вече", about="Старосту выбирает вече глав дворов; ведуньи говорят, что можно и чего нельзя, и их боятся больше, чем пана.",
                               ruler="Староста", council="Ведуньи", assembly="Вече", water="родник", custom="Обычай: праздники и жертвы назначают ведуньи",
                               offices=["Бобыль", "Хозяин", "Старейшина", "Староста"], law="Наследует старший в роду; род опекает сирот.",
                               funeral="Курган у старой ольхи"),
                       en=dict(gov_type="elder · wise women · veche", about="The veche of householders chooses the elder; the wise women say what may and may not be done, and they are feared more than any lord.",
                               ruler="Elder", council="Wise Women", assembly="Veche", water="spring", custom="Custom: feasts and offerings are the wise women's",
                               offices=["Landless", "Householder", "Elder", "Headman"], law="The eldest of the kin inherits; the kin guards orphans.",
                               funeral="A barrow by the old alder")),
    "thing": dict(belts=["northreach"], sphere=["graze", "store"], decree=["militia", "feast"], custom={"militia": 4}, children="sons", majority=15,
                  orders=dict(rule="chief", succession="elective_kin", council="elders", assembly="warriors", law_theft="blood_price", law_murder="feud"),
                  ru=dict(gov_type="ярл · тинг · хирд", about="Ярла выбирает тинг из сильного рода; хирд идёт за ярлом в набег, тинг судит и назначает виру, а не ушедший от мести платит кровью.",
                          ruler="Ярл", council="Старейшины родов", assembly="Тинг", water="ручей", custom="Обычай: набег решает ярл",
                          offices=["Трэль", "Бонд", "Хирдман", "Ярл"], law="Тинг выбирает из сыновей и братьев ярла; родичи держат дом за малолетнего.",
                          funeral="Погребальный костёр и камень с рунами"),
                  en=dict(gov_type="jarl · thing · hird", about="The thing chooses the jarl from a strong kin; the hird follows him on the raid, the thing judges and sets the wergild, and who does not flee vengeance pays in blood.",
                          ruler="Jarl", council="Elders of the Kins", assembly="Thing", water="brook", custom="Custom: the raid is the jarl's to call",
                          offices=["Thrall", "Bondi", "Hirdman", "Jarl"], law="The thing chooses among the jarl's sons and brothers; the kin holds the house for a minor.",
                          funeral="A funeral pyre and a rune stone")),
}
for gid, g in GOVS.items():
    pre = "gov.%s." % gid
    j = {"_doc": "LR-366: правление дарк фэнтези (формат content/culture/government, LR-186).", "kind": "government", "id": gid,
         "belts": g["belts"], "cultures": [c for c, d in CULTURES.items() if d["gov"] == gid and d["belt"] not in g["belts"]],
         "gov_type": pre + "gov_type", "about": pre + "about", "ruler": pre + "ruler", "council": pre + "council",
         "assembly": pre + "assembly", "offices": [pre + "office%d" % i for i in range(4)],
         "sphere": g["sphere"], "decree": g["decree"], "locks": [], "water": pre + "water", "custom": g["custom"], "custom_why": pre + "custom",
         "succession": {"id": gid, "law": "gov.succ.law." + gid, "order": ["named", "children", "spouse", "siblings", "kin"],
                        "children": g["children"], "minors": True, "majority": g["majority"],
                        "regent": ["mother", "widow", "uncle", "eldest_kin"], "funeral": "gov.succ.funeral." + gid,
                        "council": {"pass": 0.5, "size": 7, "law": 0.3, "custom": -0.3, "adult": 0.1, "minor": -0.15, "affinity": 0.6, "respect": 0.4},
                        "custom_hurt": 0.15},
         "orders": dict(g["orders"], lineage="patrilineal", residence="patrilocal")}
    if g.get("default"):
        j["default"] = True
    put("culture/government/%s.json" % gid, j)
    for lang, d in (("ru", g["ru"]), ("en", g["en"])):
        tgt = RU if lang == "ru" else EN
        for k in ("gov_type", "about", "ruler", "council", "assembly", "water", "custom"):
            tgt[pre + k] = d[k]
        for i, o in enumerate(d["offices"]):
            tgt[pre + "office%d" % i] = o
        tgt["gov.succ.law." + gid] = d["law"]
        tgt["gov.succ.funeral." + gid] = d["funeral"]

# --- traditions of the age ------------------------------------------------------------------------------
tr = orig("culture/traditions.json")
tr["traditions"] = merge_by_id(tr["traditions"], [
    {"id": "tourney", "kind": "festival", "practice": ["won_contest", "duel", "played_game"], "goals": {"have_fun": 0.06},
     "values": {"honor": 0.15, "martial": 0.15}, "trait_views": {"brave": 0.3, "proud": 0.2, "cowardly": -0.3}},
    {"id": "guild_charter", "kind": "law", "practice": ["made_tool", "made_clothes", "judged"], "goals": {"offer_trade": 0.05},
     "values": {"craft": 0.2, "order": 0.15, "wealth": 0.1}, "moodlet": "kept_custom",
     "trait_views": {"diligent": 0.3, "honest": 0.1, "lazy": -0.2}}])
put("culture/traditions.json", tr)
loc("culture.trad.tourney.name", "Турнир", "Tourney")
loc("culture.trad.tourney.desc", "Поединки и игры ради чести на праздник.", "Jousts and games for honour on feast days.")
loc("culture.trad.guild_charter.name", "Цеховая хартия", "Guild charter")
loc("culture.trad.guild_charter.desc", "Мастер держит слово цеха: мера, цена и клеймо.", "A master keeps the guild's word: measure, price and mark.")

# --- the world map, bestiary, history ------------------------------------------------------------------
wm = orig("ai/worldmap.json")
wm["terrain"]["pulls"] = [
    {"belt": "northreach", "h": 0.72, "m": 0.5, "radius_km": 40, "weight": 0.55, "_doc": "LR-366: фьорды и скалы"},
    {"belt": "fenmarch", "h": 0.32, "m": 0.92, "radius_km": 40, "weight": 0.65, "_doc": "LR-366: топи"},
    {"belt": "highmark", "h": 0.62, "m": 0.7, "radius_km": 38, "weight": 0.45, "_doc": "LR-366: чёрные леса и холмы"},
    {"belt": "heartvale", "h": 0.5, "m": 0.5, "radius_km": 40, "weight": 0.3},
    {"belt": "sunreach", "h": 0.55, "m": 0.3, "radius_km": 38, "weight": 0.45, "_doc": "LR-366: сухие солнечные холмы"},
    {"culture": "north_clan", "h": 0.55, "radius_km": 6, "weight": 0.5},
    {"culture": "fen_folk", "m": 0.85, "radius_km": 6, "weight": 0.6}]
put("ai/worldmap.json", wm)

CREATURE_BELTS = {"basilisk": ["sunreach"], "cave_spider": ["highmark", "northreach"], "draugr": ["northreach"],
                  "drowner": ["fenmarch", "heartvale", "highmark"], "griffin": ["highmark", "sunreach"],
                  "shade": ["heartvale", "highmark", "sunreach"], "upyr": ["fenmarch", "highmark"],
                  "varg": ["northreach", "fenmarch", "highmark"], "leshy": ["fenmarch", "highmark"],
                  "rusalka": ["fenmarch"], "kelpie": ["northreach", "fenmarch"]}
for cr, bl in CREATURE_BELTS.items():
    j = orig("creatures/%s.json" % cr)
    j.setdefault("mythic", {})["belts"] = bl
    put("creatures/%s.json" % cr, j)
be = orig("creatures/_bestiary.json")
be.update({"belts": ALL_BELTS, "default_belt": HOME, "belt_of_culture": {}})
put("creatures/_bestiary.json", be)

hist = orig("history/cultures.json")
mk = hist["kits"]
KIT_FROM = {"heartvale": "forest", "highmark": "forest", "sunreach": "forest", "fenmarch": "forest", "northreach": "north"}
SYL = {
    "heartvale": dict(onset=[["am", "ам"], ["bau", "бо"], ["gas", "гас"], ["thi", "ти"], ["re", "ре"], ["ay", "э"], ["lo", "ло"], ["ful", "фуль"],
                             ["jeh", "же"], ["gui", "ги"], ["ber", "бер"], ["cla", "кла"]],
                      end_m=[["ard", "ар"], ["ric", "рик"], ["aud", "о"], ["ert", "ер"], ["ain", "ен"], ["ot", "о"]],
                      end_f=[["ine", "ина"], ["elle", "ель"], ["ette", "етта"], ["ande", "анда"], ["ise", "иза"]],
                      house=[["court", "куры"], ["val", "валы"], ["mont", "моны"], ["roche", "роши"]],
                      place=[["court", "кур"], ["val", "валь"], ["mont", "мон"], ["ville", "виль"], ["fontaine", "фонтен"]]),
    "highmark": dict(onset=[["kon", "кон"], ["ul", "уль"], ["wolf", "вольф"], ["diet", "дит"], ["gott", "готт"], ["eck", "экк"], ["hart", "харт"],
                            ["rein", "рейн"], ["volk", "фольк"], ["bert", "берт"], ["sieg", "зиг"], ["lud", "люд"]],
                     end_m=[["rad", "рад"], ["rich", "рих"], ["ram", "рам"], ["hart", "харт"], ["mar", "мар"], ["wig", "виг"]],
                     end_f=[["gard", "гарда"], ["hild", "хильда"], ["trud", "труда"], ["burga", "бурга"], ["linde", "линда"]],
                     house=[["stein", "штейны"], ["berg", "берги"], ["fels", "фельсы"], ["wald", "вальды"]],
                     place=[["burg", "бург"], ["stein", "штейн"], ["furt", "фурт"], ["brunn", "брунн"], ["wald", "вальд"]]),
    "sunreach": dict(onset=[["lo", "ло"], ["mat", "мат"], ["gia", "джа"], ["ot", "от"], ["raf", "раф"], ["cos", "коз"], ["er", "эр"], ["fab", "фаб"],
                            ["lu", "лу"], ["nic", "ник"], ["vi", "ви"], ["bel", "бель"]],
                     end_m=[["enzo", "енцо"], ["eo", "ео"], ["ico", "ико"], ["ardo", "ардо"], ["ino", "ино"], ["ello", "елло"]],
                     end_f=[["ia", "ия"], ["etta", "етта"], ["ina", "ина"], ["ella", "елла"], ["ezia", "еция"]],
                     house=[["ini", "ини"], ["elli", "елли"], ["oni", "они"], ["ardi", "арди"]],
                     place=[["sole", "соле"], ["doro", "доро"], ["fiamma", "фьямма"], ["alba", "альба"], ["chiara", "кьяра"]]),
    "fenmarch": dict(onset=[["bog", "бог"], ["rad", "рад"], ["sto", "сто"], ["mir", "мир"], ["vrat", "врат"], ["dob", "доб"], ["zhel", "жел"],
                            ["lyu", "лю"], ["go", "го"], ["os", "ос"], ["vy", "вы"], ["zla", "зла"]],
                     end_m=[["dan", "дан"], ["ko", "ко"], ["slav", "слав"], ["mil", "мил"], ["mir", "мир"], ["ta", "та"]],
                     end_f=[["ava", "ава"], ["mila", "мила"], ["na", "на"], ["ena", "ена"], ["ta", "та"]],
                     house=[["ichi", "ичи"], ["ovichi", "овичи"], ["tsy", "цы"]],
                     place=[["top", "топ"], ["gat", "гать"], ["ets", "ец"], ["ovo", "ово"], ["noe", "ное"]]),
    "northreach": dict(onset=[["hal", "халь"], ["sig", "сиг"], ["thor", "тор"], ["ey", "эй"], ["rag", "раг"], ["ket", "кет"], ["ulf", "ульф"],
                              ["hrol", "хрол"], ["orm", "орм"], ["bjar", "бьяр"], ["as", "ас"], ["grim", "грим"]],
                       end_m=[["vard", "вард"], ["urd", "урд"], ["vald", "вальд"], ["ind", "инд"], ["il", "иль"], ["ar", "ар"]],
                       end_f=[["rid", "рид"], ["run", "рун"], ["hild", "хильд"], ["dis", "дис"], ["laug", "лауг"]],
                       house=[["sson", "ссоны"], ["ing", "инги"]],
                       place=[["vik", "вик"], ["fjord", "фьорд"], ["nes", "нес"], ["holm", "хольм"], ["havn", "хавн"]]),
}
kits = {}
for bid, src in KIT_FROM.items():
    k = copy.deepcopy(mk[src])
    s = SYL[bid]
    k["names"] = {"onset": s["onset"], "mid": [["e", "е"], ["a", "а"], ["i", "и"], ["o", "о"]], "end_m": s["end_m"], "end_f": s["end_f"],
                  "house": s["house"], "place": s["place"], "mid_chance": 0.2}
    kits[bid] = k
kits["fenmarch"]["biome_pref"] = {"marsh": 1.0, "forest": 0.7, "meadow": 0.4}
PROTO = {
    "heartvale": dict(values={"honor": 0.2, "piety": 0.2}, traditions=["hospitality"], orders=dict(rule="elders", succession="eldest_son")),
    "highmark": dict(values={"order": 0.25, "craft": 0.2}, traditions=["craft_pride"], orders=dict(rule="elders", succession="eldest_son")),
    "sunreach": dict(values={"wealth": 0.25, "learning": 0.15}, traditions=["haggling"], orders=dict(rule="council", succession="equal_heirs")),
    "fenmarch": dict(values={"kinship": 0.3, "nature": 0.2}, traditions=["ancestor_rites"], orders=dict(rule="elders", succession="seniority")),
    "northreach": dict(values={"martial": 0.3, "honor": 0.2}, traditions=["blood_feud"], orders=dict(rule="chief", succession="elective_kin")),
}
for bid, p in PROTO.items():
    p["orders"] = dict(p["orders"], law_theft="blood_price", law_murder="feud", lineage="patrilineal", residence="patrilocal")
    kits[bid]["proto"] = p
hist_f = {k: v for k, v in hist.items() if k not in ("kits", "overrides", "cultures")}
hist_f["_doc"] = "LR-366: культуры предыстории дарк фэнтези (формат content/history/cultures.json; наборы kits по землям)."
hist_f["cultures"] = {k: v for k, v in hist.get("cultures", {}).items() if k in CULTURE_IDS} if isinstance(hist.get("cultures"), dict) else hist.get("cultures")
hist_f["kits"] = kits
hist_f["overrides"] = {"gothic_burg": {"norms": {"punish_theft": "punish"}}, "court_vale": {"norms": {"punish_theft": "punish"}},
                       "north_clan": {"norms": {"succession": "elective_kin", "feud_tolerance": 0.7}}}
put("history/cultures.json", hist_f)
hw = orig("history/world.json")
hw["_doc"] = "LR-366: мир предыстории дарк фэнтези (формат content/history/world.json)."
hw["history"]["cultures"] = ["court_vale", "fen_folk"]
hw["history"]["start_settlements"] = [{"culture": "court_vale", "founders": 4}, {"culture": "court_vale", "founders": 3},
                                      {"culture": "fen_folk", "founders": 3}]
put("history/world.json", hw)
hp = orig("history/presets.json")
for pid, p in hp["presets"].items():
    for key in ("history.cultures", "history.start_settlements"):
        if key in p:
            p.pop(key)
hp["presets"].setdefault("border", {})["history.start_settlements"] = [{"culture": "court_vale", "founders": 4}, {"culture": "fen_folk", "founders": 4}]
hp["presets"].setdefault("realms", {})["history.cultures"] = CULTURE_IDS
hp["presets"]["realms"]["history.start_settlements"] = [{"culture": c, "founders": f} for c in CULTURE_IDS for f in (4, 4, 3)]
put("history/presets.json", hp)

# --- regional things: the age's metal, clothes, arms -------------------------------------------------------
ITEMS = [
    ("steel_bar", ["metal", "craft_raw", "trade_good"], 8, None, (1.0, [1, 1], None), ("стальной брусок", "стального бруска", "m"), "steel bar", {"material": "steel", "stack": 20}),
    ("kirtle", ["clothing"], 7, 0.3, (0.6, [2, 2], {"slot": "torso", "layer": "under", "bulk": 1}), ("котта", "котты", "f"), "kirtle", {}),
    ("surcoat", ["clothing"], 9, 0.2, (0.7, [2, 2], {"slot": "torso", "layer": "over", "bulk": 1}), ("сюрко", "сюрко", "n"), "surcoat", {}),
    ("hooded_cloak", ["clothing"], 8, 0.4, (1.2, [2, 3], {"slot": "torso", "layer": "over", "bulk": 1}), ("плащ с капюшоном", "плаща с капюшоном", "m"), "hooded cloak", {}),
    ("plate_armour", ["armour"], 60, 0.1, (16.0, [2, 3], {"slot": "torso", "layer": "armour", "bulk": 2}), ("латы", "лат", "pl"), "plate armour", {}),
    ("great_helm", ["armour"], 18, None, (2.5, [2, 2], {"slot": "head", "layer": "helm", "bulk": 1}), ("топфхелм", "топфхелма", "m"), "great helm", {}),
    ("kite_shield", ["shield", "weapon"], 14, None, (5.0, [2, 3], None), ("миндалевидный щит", "миндалевидного щита", "m"), "kite shield", {}),
    ("longsword", ["weapon"], 30, None, (1.4, [1, 4], None), ("длинный меч", "длинного меча", "m"), "longsword", {}),
    ("warhammer", ["weapon"], 20, None, (1.8, [1, 3], None), ("боевой молот", "боевого молота", "m"), "warhammer", {}),
    ("halberd", ["weapon"], 22, None, (3.0, [1, 5], None), ("алебарда", "алебарды", "f"), "halberd", {}),
    ("candle", ["offering", "offering_votive", "craft"], 1, None, (0.1, [1, 1], None), ("свеча", "свечи", "f"), "candle", {"stack": 20}),
    ("holy_symbol", ["offering", "offering_votive", "craft"], 4, None, (0.1, [1, 1], None), ("священный знак", "священного знака", "m"), "holy symbol", {"stack": 10}),
]
NATIVE = {
    "heartvale": ["kirtle", "surcoat", "hooded_cloak", "plate_armour", "great_helm", "kite_shield", "longsword", "candle", "holy_symbol",
                  "steel_bar", "iron_bar", "mail_shirt", "gambeson", "bread", "cheese"],
    "highmark": ["kirtle", "hooded_cloak", "plate_armour", "great_helm", "warhammer", "halberd", "candle", "holy_symbol", "steel_bar",
                 "iron_bar", "mail_shirt", "bread", "ale"],
    "sunreach": ["kirtle", "surcoat", "longsword", "dagger", "candle", "holy_symbol", "steel_bar", "bread", "cheese", "fish"],
    "fenmarch": ["hooded_cloak", "axe", "spear", "short_bow", "dagger", "honey", "berries", "fish", "dried_meat"],
    "northreach": ["axe", "spear", "round_shield", "mail_shirt", "iron_bar", "dried_meat", "fish", "ale"],
}
CLOTHES = {
    "heartvale": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1}, "f": {"kirtle": 1, "boots": 1, "belt": 1}, "child": {"tunic": 1}},
    "highmark": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1, "hooded_cloak": 1}, "f": {"kirtle": 1, "boots": 1, "belt": 1}, "child": {"tunic": 1}},
    "sunreach": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1}, "f": {"kirtle": 1, "belt": 1}, "child": {"tunic": 1}},
    "fenmarch": {"m": {"tunic": 1, "trousers": 1, "belt": 1}, "f": {"tunic": 1, "belt": 1}, "child": {"tunic": 1}},
    "northreach": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1}, "f": {"tunic": 1, "apron_dress": 1, "boots": 1, "belt": 1}, "child": {"tunic": 1}},
}
METAL = {"heartvale": "steel", "highmark": "steel", "sunreach": "steel", "fenmarch": "iron", "northreach": "iron"}
OFFER = {"heartvale": ["candle", "holy_symbol", "bread"], "highmark": ["candle", "holy_symbol", "bread"], "sunreach": ["candle", "holy_symbol", "bread"],
         "fenmarch": ["bread", "honey", "meat"], "northreach": ["candle", "meat", "ale"]}
reg_items = orig("ai/regional/items.json")
items, gear = [], {}
for iid, tags, val, warm, (kg, size, wear), ru, en, extra in ITEMS:
    it = {"id": iid, "tags": tags, "stack": extra.get("stack", 1), "value": val, "belts": ALL_BELTS}
    if warm is not None:
        it["warmth"] = warm
    if "material" in extra:
        it["material"] = extra["material"]
    items.append(it)
    g = {"kg": kg, "size": size}
    if wear:
        g["wear"] = wear
    if warm is not None and wear:
        g["warmth"] = warm
    gear[iid] = g
    RU["item.%s.name" % iid] = {"nom": ru[0], "gen": ru[1], "g": ru[2]}
    EN["item.%s.name" % iid] = en
# the old regional things that fit the new lands move there; the antique rest keeps its old belts and so never shows up
ITEM_BELTS = {"sarafan": ["fenmarch"], "bast_shoes": ["fenmarch"], "plaid_cloak": ["highmark", "northreach"],
              "flower_wreath": ["fenmarch", "heartvale"], "fur_cloak": ["northreach", "fenmarch"], "fur_hat": ["northreach", "fenmarch"],
              "apron_dress": ["northreach"], "brooch": ["northreach", "highmark"], "nasal_helm": ["northreach", "highmark"],
              "round_shield": ["northreach", "fenmarch"], "oval_shield": ["heartvale", "highmark"], "seax": ["northreach"],
              "bearded_axe": ["northreach"], "bronze_ingot": ALL_BELTS, "iron_bar": ALL_BELTS, "kvass": ["fenmarch"],
              "drinking_horn": ["northreach"], "sable_fur": ["fenmarch", "northreach"], "grapes": ["sunreach", "heartvale"],
              "olives": ["sunreach"], "olive_oil": ["sunreach"], "figs": ["sunreach"], "purple_dye": ["sunreach"], "sling": ["fenmarch"],
              "felt": ["highmark", "fenmarch"], "sandals": ["sunreach"]}
for it in reg_items["items"]:
    if it.get("id") in ITEM_BELTS:
        it["belts"] = ITEM_BELTS[it["id"]]
reg_items["items"] = merge_by_id(reg_items["items"], items)
put("ai/regional/items.json", reg_items)
ro = orig("ai/regional/objects.json")
OBJ_BELTS = {"olive_grove": ["sunreach"], "grapevine": ["sunreach", "heartvale"], "fig_tree": ["sunreach"]}
for o in ro.get("objects", []):
    if o.get("id") in OBJ_BELTS:
        o["belts"] = OBJ_BELTS[o["id"]]
put("ai/regional/objects.json", ro)

# --- tables keyed by culture, faith or land: the new ids take the values of their nearest old kin ----------
FROM_CULT = {"court_vale": "pastoral_hills", "gothic_burg": "slav_village", "sun_city": "polis_hellene", "fen_folk": "slav_village",
             "north_clan": "north_folk"}
FROM_BELT = {"heartvale": "forest", "highmark": "forest", "sunreach": "mediterranean", "fenmarch": "forest", "northreach": "north"}


def rekey(d, src_of):
    """Keeps the "_" keys and the new ids (copied from their old kin where they are missing); drops the old ids."""
    out = {k: v for k, v in d.items() if k.startswith("_")}
    for new, old in src_of.items():
        if new in d:
            out[new] = d[new]
        elif old in d:
            out[new] = copy.deepcopy(d[old])
    return out


ou = orig("ai/outings.json")
for v in ou["outings"]["venues"]:
    if isinstance(v.get("cultures"), dict):
        v["cultures"] = rekey(v["cultures"], FROM_CULT)
        if v.get("id") == "symposium":   # a feast of talk and wine: the merchant princes of the south
            v["cultures"] = {"sun_city": 1.4}
put("ai/outings.json", ou)
for rel in ("world/underground.json", "world/caves.json"):
    j = orig(rel)
    # the fens lie on soft sandstone and peat, with few hollows: the old steppe's rock
    j["belts"] = rekey(j["belts"], dict(FROM_BELT, fenmarch="steppe"))
    put(rel, j)
cal = orig("ai/expansion/calendar.json")
cal["culture_profiles"] = rekey(cal["culture_profiles"], dict(FROM_CULT, _template="_template"))
put("ai/expansion/calendar.json", cal)
sp_ = orig("ai/expansion/social_position.json")
gn = sp_["gender_norms"]
gn["strength"] = rekey(gn["strength"], FROM_CULT)
gn["guild"]["exclusion_strength"] = rekey(gn["guild"]["exclusion_strength"], FROM_CULT)
put("ai/expansion/social_position.json", sp_)
sv = orig("ai/craft/salvage.json")
FAITH_FROM = {"green_covenant": "old_blood", "moon_mother": "old_blood", "sky_blood": None, "many_spirits": None}
reg_out, seen = [], set()
for r in sv.get("regard", []):
    r = copy.deepcopy(r)
    if "faith" in r and r["faith"] not in FAITHS:
        r["faith"] = FAITH_FROM.get(r["faith"])
        if not r["faith"]:
            continue
    if "culture" in r and r["culture"] not in CULTURES:
        continue
    key = json.dumps({k: v for k, v in r.items() if k not in ("v", "_doc")}, sort_keys=True)
    if key in seen:
        continue
    seen.add(key)
    reg_out.append(r)
reg_out += [x for x in [{"faith": "lumen_church", "creature_tags": ["undead", "monster"], "v": 0.7},
                        {"culture": "north_clan", "creature_tags": ["beast", "monster", "predator"], "v": 0.6}]
            if json.dumps({k: v for k, v in x.items() if k != "v"}, sort_keys=True) not in seen]
sv["regard"] = reg_out
put("ai/craft/salvage.json", sv)
STEEL_ARMS = {"longsword": 3, "warhammer": 2, "halberd": 2, "great_helm": 2, "plate_armour": 6}
inter = [{"id": "make_steel_bar", "category": "work", "target": "object:forge",
          "pre": ["knows:smithing", "has:hammer", "has:iron_bar>=2", "has:charcoal>=3"],
          "eff": ["has:iron_bar-2", "has:charcoal-3", "has:steel_bar+1", "skill:smithing+0.02", "moodlet:made_something"],
          "duration": 16, "cost": 16, "fsm": "Work", "legal": [], "visibility": "public", "from_target": True, "reserve": True}]
for iid, n in STEEL_ARMS.items():
    inter.append({"id": "make_" + iid, "category": "work", "target": "object:forge",
                  "pre": ["knows:smithing", "knows:craft_steel", "has:hammer", "has:steel_bar>=%d" % n, "has:charcoal>=2"],
                  "eff": ["has:steel_bar-%d" % n, "has:charcoal-2", "has:%s+1" % iid, "skill:smithing+0.03", "moodlet:made_something"],
                  "duration": 14 + 4 * n, "cost": 14 + 4 * n, "fsm": "Work", "legal": [], "visibility": "public", "from_target": True, "reserve": True})
for iid, cloth in {"kirtle": 2, "surcoat": 2, "hooded_cloak": 3}.items():
    inter.append({"id": "make_" + iid, "category": "work", "target": "self", "pre": ["knows:weaving", "has:cloth>=%d" % cloth],
                  "eff": ["has:cloth-%d" % cloth, "has:%s+1" % iid, "skill:weaving+0.02", "moodlet:made_something"],
                  "duration": 10, "cost": 10, "fsm": "Work", "legal": [], "visibility": "private"})
inter.append({"id": "make_kite_shield", "category": "work", "target": "self",
              "pre": ["knows:carpentry", "knows:craft_steel", "has:plank>=2", "has:leather>=1"],
              "eff": ["has:plank-2", "has:leather-1", "has:kite_shield+1", "skill:carpentry+0.02", "moodlet:made_something"],
              "duration": 12, "cost": 12, "fsm": "Work", "legal": [], "visibility": "private"})
inter.append({"id": "make_candle", "category": "work", "target": "self", "pre": ["has:beeswax>=1"],
              "eff": ["has:beeswax-1", "has:candle+2", "moodlet:made_something"], "duration": 4, "cost": 4, "fsm": "Work",
              "legal": [], "visibility": "private"})
inter.append({"id": "make_holy_symbol", "category": "work", "target": "self", "pre": ["knows:carpentry", "has:log>=1"],
              "eff": ["has:log-1", "has:holy_symbol+1", "skill:carpentry+0.01", "moodlet:made_something"], "duration": 6, "cost": 6,
              "fsm": "Work", "legal": [], "visibility": "private"})
IA_RU = {"make_steel_bar": ("Переделать железо в сталь", "Refine iron into steel"), "make_longsword": ("Выковать длинный меч", "Forge a longsword"),
         "make_warhammer": ("Выковать боевой молот", "Forge a warhammer"), "make_halberd": ("Выковать алебарду", "Forge a halberd"),
         "make_great_helm": ("Выковать топфхелм", "Forge a great helm"), "make_plate_armour": ("Выковать латы", "Forge plate armour"),
         "make_kirtle": ("Сшить котту", "Sew a kirtle"), "make_surcoat": ("Сшить сюрко", "Sew a surcoat"),
         "make_hooded_cloak": ("Сшить плащ с капюшоном", "Sew a hooded cloak"), "make_kite_shield": ("Сколотить миндалевидный щит", "Build a kite shield"),
         "make_candle": ("Слепить свечи", "Make candles"), "make_holy_symbol": ("Вырезать священный знак", "Carve a holy symbol")}
for k, (ru, en) in IA_RU.items():
    loc("interaction.%s.name" % k, ru, en)
ri = orig("ai/regional/interactions.json")
ri["interactions"] = merge_by_id(ri["interactions"], inter)
put("ai/regional/interactions.json", ri)
rk = orig("ai/regional/knowledge.json")
rk["knowledge"] = merge_by_id(rk["knowledge"], [{"id": "craft_steel", "requires": [], "learn_ticks": 48, "self_ticks": None}])
put("ai/regional/knowledge.json", rk)
loc("knowledge.craft_steel.name", "кузнечное дело стали", "steelcraft")
loc("skill.craft_steel.name", "кузнечное дело стали", "steelcraft")
reg = orig("ai/regional/regions.json")
put("ai/regional/regions.json", {
    "_doc": "LR-366: вещи земель дарк фэнтези (формат content/ai/regional/regions.json): век стали, одежда, ремёсла.",
    "belts": {b: {"metal": METAL[b], "knowledge": ["craft_steel"], "clothes": CLOTHES[b], "offerings": OFFER[b], "native": NATIVE[b]} for b in ALL_BELTS},
    "cultures": {c: {"belt": d["belt"]} for c, d in CULTURES.items()},
    "races": {k: v for k, v in reg.get("races", {}).items() if k == "human"}})
gj = orig("ai/gear.json")
for k in gear:          # the old fantasy layer wrote them at the top, where nobody reads them
    gj.pop(k, None)
gj["items"].update(gear)
put("ai/gear.json", gj)
sb = orig("combat/sim_bridge.json")
sb["weapon_items"] = sb["weapon_items"] + [w for w in ["longsword", "warhammer", "halberd"] if w not in sb["weapon_items"]]
for key, add in (("weapon_of_item", {"longsword": "sword", "warhammer": "mace", "halberd": "spear"}),
                 ("armor_of_item", {"plate_armour": "bronze_plate", "great_helm": "helmet"}), ("shield_of_item", {"kite_shield": "kite"})):
    sb.setdefault(key, {}).update(add)
put("combat/sim_bridge.json", sb)

# --- buildings: the procedural house styles of the five lands ------------------------------------------------
b3 = orig("sprites_2d/build3d.json")
b3["styles"].update({
    "chateau": {"wall": "stone", "roof": "tile", "pitch": 0.8, "eave_m": 0.3, "gable_over_m": 0.25, "wall_m": 3.0, "shapes": ["gable", "hip", "hip"],
                "trim": "#3a3530", "door": "#4a3a2a", "plinth": "#8c877c", "interior": "#d6c9a8", "shutters": "#3d5a7a", "moss": 0.15,
                "chimney": 0.7, "porch": 0.2, "materials": {"log": "stone", "plank": "plank", "daub": "daub", "stone": "stone", "brick": "stone"}},
    "gothic": {"wall": "daub", "roof": "tile", "pitch": 1.1, "eave_m": 0.25, "gable_over_m": 0.2, "wall_m": 3.2, "shapes": ["gable"],
               "trim": "#1f1914", "door": "#3a2418", "plinth": "#5e5a54", "interior": "#bfb29a", "shutters": "#3b2a22", "moss": 0.35,
               "chimney": 0.8, "porch": 0.1, "materials": {"log": "daub", "plank": "daub", "daub": "daub", "stone": "stone", "brick": "stone"}},
    "palazzo": {"wall": "stone", "roof": "tile", "pitch": 0.3, "eave_m": 0.45, "gable_over_m": 0.3, "wall_m": 3.4, "shapes": ["hip", "hip", "gable"],
                "trim": "#7a5a3a", "door": "#5a3420", "plinth": "#b0a690", "interior": "#e8d9b8", "shutters": "#5a7a3a", "moss": 0.05,
                "chimney": 0.3, "porch": 0.5, "materials": {"log": "stone", "plank": "plank", "daub": "stone", "stone": "stone", "brick": "stone"}},
    "izba": {"wall": "log", "roof": "thatch", "pitch": 0.7, "eave_m": 0.55, "gable_over_m": 0.4, "wall_m": 2.3, "shapes": ["gable"],
             "trim": "#2b2118", "door": "#3a2b1c", "plinth": "#5a5448", "interior": "#7a5e40", "shutters": "#6a4a2a", "moss": 0.7,
             "chimney": 0.2, "porch": 0.4, "materials": {"log": "log", "plank": "plank", "daub": "log", "stone": "log", "brick": "log"}},
    "longhouse": {"wall": "plank", "roof": "turf", "pitch": 0.45, "eave_m": 0.6, "gable_over_m": 0.45, "wall_m": 2.4, "shapes": ["gable"],
                  "trim": "#2a2018", "door": "#3a2a1a", "plinth": "#6a6660", "interior": "#7c6046", "moss": 0.5,
                  "chimney": 0.0, "porch": 0.2, "materials": {"log": "plank", "plank": "plank", "daub": "plank", "stone": "stone", "brick": "stone"}}})
put("sprites_2d/build3d.json", b3)
bm = orig("sprites_2d/build_mats.json")
bm["style_sets"].update({"chateau": "forest", "gothic": "forest", "palazzo": "hellenic", "izba": "forest", "longhouse": "norse"})
put("sprites_2d/build_mats.json", bm)
for th, belts in (("forest", ["heartvale", "highmark", "fenmarch"]), ("hellenic", ["sunreach"]), ("northern", ["northreach"]),
                  ("steppe", []), ("egyptian", []), ("assyrian", [])):
    j = orig("ui/themes/%s.json" % th)
    j["belts"] = belts
    put("ui/themes/%s.json" % th, j)
for bid, (blurb_ru, blurb_en, mat_ru, mat_en) in {
        "heartvale": ("Деревня под белым замком: виноградник сеньора, барщина, приход и турнир, на который тебя не позовут.",
                      "A village under the white castle: the seigneur's vineyard, corvee, a parish and a tourney you won't be invited to.",
                      "камень, черепица, ставни", "stone, tile, shutters"),
        "highmark": ("Бург под шпилем: цех, хартия, рынок, колесо на площади и чёрный лес за стеной.",
                     "A burg beneath the spire: the guild, the charter, the market, the wheel on the square and the black forest beyond the wall.",
                     "фахверк, крутая черепица, камень", "timber frame, steep tile, stone"),
        "sunreach": ("Город юга: торговый дом, долги, фрески, вино и кинжал под плащом.",
                     "A city of the south: a merchant house, debts, frescoes, wine and a dagger under the cloak.",
                     "мрамор, черепица, лоджии", "marble, tile, loggias"),
        "fenmarch": ("Село на гати: торф, рыба, туман, нищета и старые боги, которым всё ещё носят кровь.",
                     "A village on the log road: peat, fish, mist, poverty and old gods who are still brought blood.",
                     "брёвна, солома, мох", "logs, thatch, moss"),
        "northreach": ("Длинный дом у фьорда: ярл, тинг, набег по весне и зима на полгода.",
                       "A longhouse by the fjord: the jarl, the thing, a raid in spring and a half-year winter.",
                       "доски, дёрн, камень", "planks, turf, stone")}.items():
    loc("ui2d.nl.belt.%s.blurb" % bid, blurb_ru, blurb_en)
    loc("ui2d.nl.belt.%s.mat" % bid, mat_ru, mat_en)
FOUNDERS = {
    "heartvale": [("hedge_knight", "hardy", "proud", "Безземельный рыцарь", "Служил трём сеньорам и ни одному не остался должен.", "Hedge knight", "Served three seigneurs and owed none of them."),
                  ("runaway_serf", "diligent", "stubborn", "Беглый крепостной", "Ушёл от барщины, и год с днём его не нашли.", "Runaway serf", "Fled the corvee, and for a year and a day no one found him.")],
    "highmark": [("guild_master", "handy", "unscrupulous", "Цеховой мастер", "Поднял дом молотком и векселем.", "Guild master", "Raised the house with a hammer and a bill of exchange."),
                 ("acolyte", "pious", "stubborn", "Расстрига", "Ушёл из монастыря, но не из веры.", "Unfrocked monk", "Left the cloister but not the faith.")],
    "sunreach": [("merchant", "sociable", "greedy", "Купец", "Сколотил состояние на пряностях и потерял его на долгах.", "Merchant", "Made a fortune in spice and lost it in debt."),
                 ("condottiere", "hardy", "unscrupulous", "Кондотьер", "Продавал меч тому, кто платил больше.", "Condottiere", "Sold his sword to whoever paid more.")],
    "fenmarch": [("witch", "curious", "fickle", "Ведунья", "Знает травы, сны и то, о чём на исповеди молчат.", "Wise woman", "Knows herbs, dreams and what is kept silent at confession."),
                 ("peat_cutter", "hardy", "loner", "Торфяник", "Резал торф там, где другие тонули.", "Peat cutter", "Cut peat where others drowned.")],
    "northreach": [("raider", "hardy", "proud", "Хирдман", "Ходил в набег с ярлом и вернулся с добычей.", "Hirdman", "Went raiding with the jarl and came home with loot."),
                   ("skald", "curious", "loner", "Скальд", "Помнит висы и родословные всех домов фьорда.", "Skald", "Remembers the verses and lineages of every house of the fjord.")]}
nl = orig("ui/new_lineage.json")
nl["founders"] = {bid: [{"id": f[0], "gift": f[1], "curse": f[2]} for f in fs] for bid, fs in FOUNDERS.items()}
for fs in FOUNDERS.values():
    for f in fs:
        loc("ui2d.nl.founder.%s.name" % f[0], f[3], f[5])
        loc("ui2d.nl.founder.%s.desc" % f[0], f[4], f[6])
put("ui/new_lineage.json", nl)
cc = orig("ai/character_creation.json")
cc["races"] = ["human"]
cc["look"]["skins"] = ["human"]
put("ai/character_creation.json", cc)
p3 = orig("sprites_2d/pawns3d.json")
p3["peoples"] = ["human"]
put("sprites_2d/pawns3d.json", p3)
lp = orig("sprites_2d/lpc2d.json")
if isinstance(lp.get("peoples"), dict):
    lp["peoples"] = {k: v for k, v in lp["peoples"].items() if k == "human"} or {"human": {}}
put("sprites_2d/lpc2d.json", lp)
OUTFIT = {"court_vale": ("forest_shirt", "north_shirt", "north_mail", "forest_druid"),
          "gothic_burg": ("north_shirt", "forest_shirt", "north_mail", "forest_druid"),
          "sun_city": ("forest_shirt", "north_shirt", "north_mail", "forest_druid"),
          "fen_folk": ("forest_hunter", "forest_shirt", "north_hide", "forest_druid"),
          "north_clan": ("north_shirt", "north_fur", "north_mail", "north_shaman")}
fg = orig("sprites_2d/figures2d.json")
fg["cultures"] = {c: {"daily": o[0], "festive": o[1], "war": o[2], "rite": o[3]} for c, o in OUTFIT.items()}
fg["cultures_people"] = {c: "human" for c in CULTURES}
hp_fig = dict(fg["peoples"]["human"], culture="court_vale", name="Люди")
fg["peoples"] = {"human": hp_fig}
fg["default_people"] = "human"
put("sprites_2d/figures2d.json", fg)
# the pictures of the age's things borrow the sprites of their kin (sword, mail, tunic...)
ICONS = {"steel_bar": ("it_ingot", {}, "≡", "M"), "kirtle": ("it_tunic", {}, "Ѧ", "r"), "surcoat": ("it_tunic", {}, "Ѧ", "b"),
         "hooded_cloak": ("it_cloak", {}, "Ѧ", "n"), "plate_armour": ("it_mail", {}, "Ѫ", "M"), "great_helm": ("it_helmet", {}, "Ω", "M"),
         "kite_shield": ("ic_shield", {}, "†", "t"), "longsword": ("it_sword", {}, "†", "m"), "warhammer": ("it_hammer", {"n": "N"}, "†", "m"),
         "halberd": ("it_spear", {}, "†", "m"), "candle": ("it_candle", {}, "і", "y"), "holy_symbol": ("it_charm", {}, "✝", "y")}
rs = orig("sprites_2d/resources.json")
for iid, (spr, rc, gl, col) in ICONS.items():
    rs["items"].setdefault(iid, {"sprite": spr, "recolour": rc, "glyph": gl, "colour": col, "pack": "regional"})
put("sprites_2d/resources.json", rs)


# --- write --------------------------------------------------------------------------------------------
def dump(j):
    return json.dumps(j, ensure_ascii=False, indent=1) + "\n"


_DEC = json.JSONDecoder()


def _ws(t, i):
    while i < len(t) and t[i] in " \t\r\n":
        i += 1
    return i


def _members(t, i):
    """The members of the JSON object that starts at t[i] == '{': [(key, value_start, value_end)], end."""
    out, i = [], _ws(t, i + 1)
    while t[i] != "}":
        key, i = _DEC.raw_decode(t, i)
        i = _ws(t, i)
        assert t[i] == ":"
        vs = _ws(t, i + 1)
        _, ve = _DEC.raw_decode(t, vs)
        out.append((key, vs, ve))
        i = _ws(t, ve)
        if t[i] == ",":
            i = _ws(t, i + 1)
    return out, i + 1


def _elements(t, i):
    """The elements of the JSON array that starts at t[i] == '[': [(start, end)], end."""
    out, i = [], _ws(t, i + 1)
    while t[i] != "]":
        _, e = _DEC.raw_decode(t, i)
        out.append((i, e))
        i = _ws(t, e)
        if t[i] == ",":
            i = _ws(t, i + 1)
    return out, i + 1


def _inline(v):
    return json.dumps(v, ensure_ascii=False, separators=(", ", ": "))


def patch_text(t, new):
    """The text t (a JSON object) changed to hold `new`, touching only the values that differ: the file keeps its layout."""
    if json.loads(t) == new:
        return t

    def rec(i, old, new):   # -> the new text of the value at t[i:], its end
        _, end = _DEC.raw_decode(t, i)
        if isinstance(old, list) and isinstance(new, list) and len(new) >= len(old) > 0:
            els, end = _elements(t, i)
            pieces, pos = [], i
            for (es, ee), o, n in zip(els, old, new):
                if o != n:
                    txt, _ = rec(es, o, n)
                    pieces.append(t[pos:es] + txt)
                    pos = ee
            last = els[-1][1]
            pieces.append(t[pos:last])
            if len(new) > len(old):
                ls, _ = els[-1]
                ln = t.rfind("\n", i, ls)
                sep = (",\n" + t[ln + 1:ls]) if ln >= 0 and "\n" in t[els[0][0] - 50 if False else i:ls] else ", "
                pieces.append("".join(sep + _inline(x) for x in new[len(old):]))
            return "".join(pieces) + t[last:end], end
        if not (isinstance(old, dict) and isinstance(new, dict)):
            v = _inline(new)
            return (v if len(v) <= 110 else json.dumps(new, ensure_ascii=False, indent=1)), end
        mem, end = _members(t, i)
        if [k for k in old if k in new] == [k for k in new if k in old] and set(new) == set(old):
            pieces, pos = [], i
            for key, vs, ve in mem:
                if old[key] != new[key]:
                    txt, _ = rec(vs, old[key], new[key])
                    pieces.append(t[pos:vs] + txt)
                    pos = ve
            return "".join(pieces) + t[pos:end], end
        # keys come or go: the object is set anew, its members keep their own text
        body = t[i:end]
        multi = "\n" in body
        if mem:
            ks = t.rfind('"', i, mem[0][1] - 1)
            ks = t.rfind('"', i, ks)
            line0 = t.rfind("\n", i, ks)
            ind = t[line0 + 1:ks] if multi and line0 >= 0 else " "
        else:
            ind = " "
        close_ind = ""
        if multi:
            ln = t.rfind("\n", i, end - 1)
            close_ind = t[ln + 1:end - 1] if ln >= 0 else ""
        span = {k: (vs, ve) for k, vs, ve in mem}
        parts = []
        for k, v in new.items():
            if k in span and old.get(k) == v:
                vt = t[span[k][0]:span[k][1]]
            elif k in span:
                vt, _ = rec(span[k][0], old[k], v)
            else:
                vt = _inline(v)
            parts.append(json.dumps(k, ensure_ascii=False) + ": " + vt)
        if multi:
            return "{\n" + ",\n".join(ind + p_ for p_ in parts) + "\n" + close_ind + "}", end
        return "{" + ", ".join(parts) + "}", end

    i = _ws(t, 0)
    txt, end = rec(i, json.loads(t), new)
    res = t[:i] + txt + t[end:]
    try:
        if json.loads(res) == new:
            return res
    except ValueError:
        pass
    return dump(new)


def git_mv(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(["git", "mv", "-k", str(src), str(dst)], cwd=ROOT, capture_output=True)
    if src.exists():   # not tracked: move by hand
        shutil.move(str(src), str(dst))


def archive():
    """Moves the replaced base files to archive/obsolete_mythic (once: a moved file is not there any more)."""
    keep = {BASE / k for k in KEEP}
    moved = 0
    for rel in ARCHIVE:
        p = BASE / rel.rstrip("/")
        if not p.exists():
            continue
        files = [x for x in p.rglob("*") if x.is_file()] if p.is_dir() else [p]
        for f in files:
            r = f.relative_to(BASE)
            if f in keep or r.as_posix() in FILES:   # ours (a rerun): stays
                continue
            # the old fantasy layer: its non-human peoples are not obsolete, they wait for their turn
            dst = (ROOT / "archive" / "races_later" / "content" / r) if rel in ("settings/fantasy/", "scenarios_fantasy/") \
                else (ARCH / r)
            if dst.exists():
                f.unlink()
            else:
                git_mv(f, dst)
            moved += 1
    # a base file this script rewrites keeps its old self in the archive too
    for rel in FILES:
        src, dst = BASE / rel, ARCH / rel
        was = subprocess.run(["git", "cat-file", "-e", "main:content/" + rel], cwd=ROOT, capture_output=True).returncode == 0
        if was and src.exists() and not dst.exists():
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
    return moved


def strip_loc(lang, keys):
    """Our keys must not stand twice in the base loc (a duplicate is a load warning): the old copies go,
    line by line (the files keep their layout); the old file is kept in the archive first."""
    import re
    d = BASE / "loc" / lang
    for f in sorted(d.glob("*.json")):
        if f.name == LOC_FILE:
            continue
        j = json.loads(f.read_text(encoding="utf-8"))
        hit = [k for k in j if k in keys]
        if not hit:
            continue
        dst = ARCH / "loc" / lang / f.name
        if not dst.exists():
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, dst)
        want = {k: v for k, v in j.items() if k not in keys}
        lines = f.read_text(encoding="utf-8").split("\n")
        out = []
        for ln in lines:
            m = re.match(r'^\s*"((?:[^"\\]|\\.)*)"\s*:', ln)
            if m and m.group(1) in hit:
                try:   # only a whole one-line value
                    json.loads("{" + ln.strip().rstrip(",") + "}")
                    continue
                except ValueError:
                    pass
            out.append(ln)
        text = "\n".join(out)
        text = re.sub(r",(\s*\n\s*})", r"\1", text)
        try:
            ok = json.loads(text) == want
        except ValueError:
            ok = False
        f.write_text(text if ok else dump(want), encoding="utf-8")


def mythic_setting():
    """The archive as a setting: its files over the base, the dark world's own files hidden."""
    hide = sorted(rel for rel in FILES if not (ARCH / rel).exists() and not rel.startswith("settings/"))
    hide += ["loc/ru/" + LOC_FILE, "loc/en/" + LOC_FILE]
    j = {"_doc": "LR-366: мифическая античность в архиве — сеттинг мод-папки archive/obsolete_mythic (игра его не грузит). "
                 "Его файлы — прежняя база; hide прячет файлы мира дарк фэнтези. Тесты механик нелюдей: tests/mythic_layer.hpp.",
         "name": "setting.mythic.name", "desc": "setting.mythic.desc", "order": 9, "tech_level": "bronze", "hide": hide}
    (ARCH / "setting.json").write_text(dump(j), encoding="utf-8")


def main():
    check = "--check" in sys.argv
    out = {}
    for rel, j in FILES.items():
        src = ARCH / rel if (ARCH / rel).exists() else BASE / rel
        if (BASE / rel).exists() and src.exists() and not str(rel).startswith(("species/", "culture/religions/", "culture/government/", "pantheon/liks/", "settings/")):
            out[BASE / rel] = patch_text(src.read_text(encoding="utf-8"), j)
        else:
            out[BASE / rel] = dump(j)
    for lang, d in (("ru", RU), ("en", EN)):
        out[BASE / "loc" / lang / LOC_FILE] = dump(dict({"_doc": "LR-366: тексты мира дарк фэнтези (tools/content_gen/gen_setting_dark.py)."},
                                                        **dict(sorted(d.items()))))
    if check:
        bad = [str(p.relative_to(ROOT)) for p, t in out.items() if not p.exists() or p.read_text(encoding="utf-8") != t]
        bad += ["not archived: " + r for r in ARCHIVE if (BASE / r.rstrip("/")).exists() and r.rstrip("/") + "/" != r
                and not any((BASE / k) == BASE / r for k in KEEP)]
        for b in bad:
            print("differs:", b)
        sys.exit(1 if bad else 0)
    moved = archive()
    mythic_setting()
    for lang, d in (("ru", RU), ("en", EN)):
        strip_loc(lang, set(d.keys()))
    for p, text in out.items():
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
    print("archived %d files, wrote %d files" % (moved, len(out)))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""LR-288: the setting «medieval fantasy» as a data layer content/settings/fantasy/.

Writes the layer (it mirrors content/: what it has replaces the base file, "_merge" files merge
into it, setting.json hides the base folders the setting replaces whole) and the loc keys
content/loc/{ru,en}/setting_fantasy.json (kept in the base loc: the new-game screen names the
settings and their belts whichever setting is in play).

Generic high-medieval fantasy of the genre (kingdoms, elves, dwarves, halflings, gnomes, orcs,
goblins, ogres, dragons) with names and gods of our own: no names or lore of other games or books.

    python tools/content_gen/gen_setting_fantasy.py          # writes the files
    python tools/content_gen/gen_setting_fantasy.py --check  # differs from the files? exit 1
"""
import copy, json, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "content"
OUT = BASE / "settings" / "fantasy"
FILES = {}   # relative path under OUT (or "loc/..." under BASE) -> json
RU, EN = {}, {}


def put(rel, data):
    FILES[rel] = data


def loc(key, ru, en):
    RU[key] = ru
    EN[key] = en


def base(rel):
    return json.loads((BASE / rel).read_text(encoding="utf-8"))


# --- the setting ---------------------------------------------------------------------------
put("setting.json", {
    "_doc": "LR-288: сеттинг «средневековое фэнтези» (content/settings/<id>/ — слой данных поверх content/, sim/data_fs.hpp). "
            "hide: папки и файлы базы, которые сеттинг заменяет целиком (свои лежат здесь же); keep: исключения. "
            "Генерируется tools/content_gen/gen_setting_fantasy.py.",
    "name": "setting.fantasy.name", "desc": "setting.fantasy.desc", "order": 2, "tech_level": "steel",
    "hide": ["species/", "culture/religions/", "culture/government/", "pantheon/liks/",
             "creatures/albasty.json", "creatures/aydahar.json", "creatures/jackal_guard.json", "creatures/kelpie.json",
             "creatures/kurgan_spirit.json", "creatures/leshy.json", "creatures/nemean_lion.json", "creatures/nereid.json",
             "creatures/rusalka.json", "creatures/scarab_swarm.json", "creatures/siren.json", "creatures/zmey_gorynych.json",
             "creatures/gorgon.json", "culture/rites/sea.json", "culture/rites/wine.json"],
    "keep": ["culture/government/_rules.json", "species/README.md"],
})
loc("setting.fantasy.name", "Средневековое фэнтези", "Medieval fantasy")
loc("setting.fantasy.desc",
    "Королевства и вольные города, эльфийские леса, гномьи чертоги в горах, тихие долины полуросликов и орочьи пустоши. Сталь, замки, рыцари и храмы.",
    "Kingdoms and free cities, elven woods, dwarven halls under the mountains, quiet halfling dales and orc wastes. Steel, castles, knights and temples.")
loc("setting.mythic.name", "Мифическая античность", "Mythic antiquity")
loc("setting.mythic.desc",
    "Сборная мифология одного континента: Эллада, Нил, Средние леса, Север и степь. Бронза и ранее железо, боги с ликами по поясам.",
    "A gathered mythology of one continent: Hellas, the Nile, the Middle Woods, the North and the steppe. Bronze and early iron, gods with faces by belt.")
for lvl, ru, en in [("bronze", "Век: бронза и раннее железо", "Age: bronze and early iron"),
                    ("steel", "Век: сталь, замки, латы", "Age: steel, castles, plate")]:
    loc("setting.tech." + lvl, ru, en)

# --- belts -----------------------------------------------------------------------------------
BELTS = {
    "heartland": dict(order=1, at=[0, 0], radius_km=28, climate="temperate", map_culture="crown_village",
                      cultures=["crown_village", "free_city", "outlaw_band"],
                      layout=[("town", "free_city"), ("village", "crown_village"), ("village", "crown_village"),
                              ("keep", "crown_village"), ("monastery", "crown_village"), ("bandit_camp", "outlaw_band")],
                      ru=("Срединные королевства", "Пашни, замки и ярмарочные города: короны, гильдии и храмы Зари."),
                      en=("the Heartland Kingdoms", "Fields, castles and market towns: crowns, guilds and the temples of the Dawn.")),
    "greenwood": dict(order=2, at=[0, 1], radius_km=26, climate="temperate", map_culture="warden_lodge",
                      cultures=["warden_lodge", "elven_court"],
                      layout=[("village", "warden_lodge"), ("village", "warden_lodge"), ("monastery", "warden_lodge"),
                              ("elf_grove", "elven_court"), ("elf_grove", "elven_court")],
                      ru=("Вечнолесье", "Древний лес: эльфийские дворы под кронами и заставы лесных стражей на опушках."),
                      en=("the Wildwood", "An old forest: elven courts under the boughs and the wardens' lodges at its edges.")),
    "dales": dict(order=3, at=[-1, 0.2], radius_km=22, climate="temperate", map_culture="dale_halflings",
                  cultures=["dale_halflings", "crown_village"],
                  layout=[("village", "dale_halflings"), ("village", "dale_halflings"), ("village", "dale_halflings"),
                          ("keep", "crown_village")],
                  ru=("Тихие долы", "Холмы, сады и пивоварни полуросликов; королевский замок присматривает за дорогой."),
                  en=("the Quiet Dales", "Hills, orchards and brewhouses of the halflings; a royal keep watches the road.")),
    "ironpeaks": dict(order=4, at=[0.8, 1.6], radius_km=26, climate="cold", map_culture="mountain_hold",
                      cultures=["mountain_hold", "gnome_warren", "ogre_clan"],
                      layout=[("dwarf_hold", "mountain_hold"), ("dwarf_hold", "mountain_hold"), ("village", "gnome_warren"),
                              ("village", "mountain_hold"), ("orc_hold", "ogre_clan")],
                      ru=("Железные пики", "Горы с чертогами гномов, мастерскими гномиков-изобретателей и логовами огров."),
                      en=("the Iron Peaks", "Mountains of dwarven halls, tinkering gnome warrens and ogre dens.")),
    "ashlands": dict(order=5, at=[1.3, 0.2], radius_km=28, climate="dry", map_culture="orc_horde",
                     cultures=["orc_horde", "goblin_warren", "wyrm_lair"],
                     layout=[("orc_hold", "orc_horde"), ("orc_hold", "orc_horde"), ("village", "orc_horde"),
                             ("goblin_warren", "goblin_warren"), ("goblin_warren", "goblin_warren"), ("dragon_lair", "wyrm_lair")],
                     ru=("Пепельные пустоши", "Сухие земли за перевалами: орды орков, гоблинские норы и старый змей на вулкане."),
                     en=("the Cinder Wastes", "Dry lands beyond the passes: orc hordes, goblin warrens and an old wyrm on the volcano.")),
}
belts_json = {
    "_doc": "LR-288: пояса континента сеттинга «средневековое фэнтези» (формат content/world/belts.json, LR-166).",
    "home": "heartland", "belt_km": 70, "belts": {}}
for bid, b in BELTS.items():
    belts_json["belts"][bid] = {"order": b["order"], "at": b["at"], "radius_km": b["radius_km"], "map_culture": b["map_culture"],
                                "climate": b["climate"], "cultures": b["cultures"],
                                "layout": [{"template": t, "culture": c} for t, c in b["layout"]]}
    loc("world.belt.%s.name" % bid, b["ru"][0], b["en"][0])
    loc("world.belt.%s.desc" % bid, b["ru"][1], b["en"][1])
    loc("belt.%s.name" % bid, b["ru"][0], b["en"][0])
put("world/belts.json", belts_json)
ALL_BELTS = list(BELTS)

# --- peoples ---------------------------------------------------------------------------------
REGION = {"human": ["heartland", "dales", "greenwood"], "half_elf": ["greenwood", "heartland"], "half_orc": ["ashlands", "heartland"],
          "elf": ["greenwood"], "dwarf": ["ironpeaks"], "gnome": ["ironpeaks"], "halfling": ["dales"], "orc": ["ashlands"],
          "goblin": ["ashlands", "ironpeaks"], "ogre": ["ironpeaks"], "troll": ["ironpeaks", "ashlands"], "dragon": ["ashlands"]}
CULTURE_DEFAULT = {"human": "crown_village", "half_elf": "warden_lodge", "half_orc": "outlaw_band", "elf": "elven_court",
                   "dwarf": "mountain_hold", "gnome": "gnome_warren", "halfling": "dale_halflings", "orc": "orc_horde",
                   "goblin": "goblin_warren", "ogre": "ogre_clan", "troll": "ogre_clan", "dragon": "wyrm_lair"}
KINDS = list(REGION)


def people(sid, src=None, **over):
    j = copy.deepcopy(base("species/%s.json" % (src or sid)))
    j["id"] = sid
    j.update(over)
    j["region"] = REGION[sid]
    j["culture_default"] = CULTURE_DEFAULT[sid]
    j["settles"] = True
    j.pop("base", None)
    j.pop("kin", None)
    if "life" in j:
        j["life"]["interbreed"] = {k: v for k, v in j["life"].get("interbreed", {}).items() if k in KINDS and v in KINDS}
    j["relations_bias"] = {k: v for k, v in j.get("relations_bias", {}).items() if k in KINDS}
    return j


sp = {}
sp["human"] = people("human", desc="species.human.desc", settlement_tag="human")
sp["human"]["_doc"] = "LR-288: люди королевств — сами селятся (в античном сеттинге человек — только база народов)."
sp["human"]["relations_bias"].update({"halfling": 0.1, "gnome": 0.05})
for s in ["elf", "dwarf", "orc", "goblin", "half_elf", "half_orc", "troll", "ogre", "dragon"]:
    sp[s] = people(s)
sp["elf"]["relations_bias"].update({"halfling": 0.1, "gnome": 0.0})
sp["dwarf"]["relations_bias"].update({"gnome": 0.2, "halfling": 0.05})
sp["halfling"] = people("halfling", "human", glyph="f", tags=["folk", "small"], settlement_tag="human", desc="species.halfling.desc",
                        _doc="LR-288: полурослики долов: маленькие, ловкие и неприметные, любят сад, пиво и стол; войну не любят.")
sp["halfling"]["body"] = {"height_m": 1.05, "mass_kg": 32, "sprite_px": 15, "night_vision": 0.2, "speed_mult": 0.92, "reach_mult": 0.72,
                          "pawn": {"head": "round", "build": "plump", "nose": "small", "ears": "medium", "beard": "never",
                                   "hair_m": "curly curly short bald", "hair_f": "curly long bun braids", "beards": "none"}}
sp["halfling"]["life"] = {"adult_years": 20, "elder_years": 80, "lifespan_years": 110, "fertility": 1.1, "interbreed": {}}
sp["halfling"]["stats"] = {"agility": 0.1, "composure": 0.08, "charisma": 0.04, "strength": -0.12, "endurance": 0.02}
sp["halfling"]["aptitudes"] = {"cooking": {"learn": 1.4, "cap": 1.15}, "brewing": {"learn": 1.35, "cap": 1.15},
                               "gardening": {"learn": 1.35, "cap": 1.15}, "stealth": {"learn": 1.4, "cap": 1.2},
                               "throwing": {"learn": 1.3, "cap": 1.1}, "smithing": {"learn": 0.85, "cap": 0.95}}
sp["halfling"]["traits_pool"] = {"generous": 1.4, "sociable": 1.4, "gluttonous": 1.5, "patient": 1.2, "curious": 1.2}
sp["halfling"]["relations_bias"] = {"human": 0.1, "elf": 0.1, "dwarf": 0.05, "gnome": 0.15, "orc": -0.35, "goblin": -0.3,
                                    "ogre": -0.3, "troll": -0.4, "dragon": -0.5}
sp["gnome"] = people("gnome", "dwarf", glyph="n", tags=["folk", "small", "stone"], settlement_tag="dwarf", desc="species.gnome.desc",
                     _doc="LR-288: гномики гор: маленькие изобретатели и ювелиры, живут долго, любопытны, дружат с гномами.")
sp["gnome"]["body"] = {"height_m": 0.95, "mass_kg": 25, "sprite_px": 14, "night_vision": 0.7, "speed_mult": 0.95, "reach_mult": 0.7,
                       "skin": "#e0b090",
                       "pawn": {"head": "big", "build": "wiry", "nose": "big", "ears": "medium", "beard": "long",
                                "hair_m": "tuft short bald mohawk", "hair_f": "bun ponytail braids curly", "beards": "long full goatee"}}
sp["gnome"]["life"] = {"adult_years": 25, "elder_years": 160, "lifespan_years": 220, "fertility": 0.6, "interbreed": {}}
sp["gnome"]["stats"] = {"intellect": 0.12, "agility": 0.04, "perception": 0.04, "strength": -0.14, "willpower": 0.02}
sp["gnome"]["aptitudes"] = {"toolmaking": {"learn": 1.45, "cap": 1.2}, "jewelry": {"learn": 1.4, "cap": 1.2},
                            "alchemy": {"learn": 1.35, "cap": 1.15}, "literacy": {"learn": 1.3, "cap": 1.15},
                            "mining": {"learn": 1.2, "cap": 1.05}, "carpentry": {"learn": 1.2, "cap": 1.05}}
sp["gnome"]["traits_pool"] = {"curious": 1.8, "handy": 1.5, "fickle": 1.2, "sociable": 1.1}
sp["gnome"]["relations_bias"] = {"dwarf": 0.2, "halfling": 0.15, "human": 0.05, "elf": 0.0, "goblin": -0.35, "orc": -0.3,
                                 "ogre": -0.3, "troll": -0.35, "dragon": -0.5}
sp["human"]["life"]["interbreed"] = {"elf": "half_elf", "orc": "half_orc", "half_elf": "half_elf", "half_orc": "half_orc"}
for s, j in sp.items():
    put("species/%s.json" % s, j)
loc("species.halfling.name", "полурослик", "halfling")
loc("species.halfling.desc", "Маленький мирный народ долов: ловкие, неприметные, любят сад, пиво и долгий стол. В бою берут камнем и хитростью.",
    "A small, peaceful folk of the dales: nimble and unseen, fond of gardens, ale and a long table. In a fight they use stones and wit.")
loc("species.gnome.name", "гномик", "gnome")
loc("species.gnome.desc", "Маленький горный народ рядом с гномами: изобретатели, ювелиры и алхимики, живут долго и всему удивляются.",
    "A small mountain folk beside the dwarves: tinkers, jewellers and alchemists; long-lived and curious about everything.")
loc("species.human.desc", "Люди королевств: пахари, ремесленники, рыцари и купцы. Живут недолго, зато их много и они всюду.",
    "The folk of the kingdoms: ploughmen, craftsmen, knights and merchants. Short-lived, but many and everywhere.")

settle = {"_doc": "LR-288: состав поселений сеттинга фэнтези (формат content/species/settle.json).",
          "default_race": "human", "map": {"culture": "crown_village", "kind": "village"},
          "realm_templates": {"village": {"culture": "crown_village"}, "town": {"culture": "free_city"},
                              "keep": {"culture": "crown_village"}, "monastery": {"culture": "crown_village"},
                              "bandit_camp": {"culture": "outlaw_band"}, "dwarf_hold": {"culture": "mountain_hold"},
                              "elf_grove": {"culture": "elven_court"}, "orc_hold": {"culture": "orc_horde"},
                              "goblin_warren": {"culture": "goblin_warren"}, "troll_den": {"culture": "ogre_clan"},
                              "dragon_lair": {"culture": "wyrm_lair"}},
          "kin_child": "father"}
put("species/settle.json", settle)
put("species/migrate.json", {"_doc": "LR-288: в фэнтези миграции старых id нет (сейвы помнят свой сеттинг).",
                             "races": {}, "cultures": {}, "faiths": {}, "default_race_by_culture": {"*": "human"}})

# --- cultures --------------------------------------------------------------------------------
INTIMACY = {"adults_only": True, "min_age_years": 18}
NAMES = {
    "crown": (["Aldric", "Anselm", "Bertram", "Cedric", "Edmund", "Godfrey", "Hugh", "Osric", "Roland", "Walter", "Gerard", "Tobin"],
              ["Adela", "Beatrice", "Cecily", "Edith", "Elinor", "Isolde", "Matilda", "Rosamund", "Agnes", "Mirabel", "Joan", "Avice"],
              ["Ashford", "Brightwater", "Dunmere", "Eastbrook", "Fairhollow", "Hartwell", "Kingsmead", "Oakhurst", "Redmarsh", "Westcombe"]),
    "city": (["Benedek", "Corvin", "Dario", "Emeric", "Lorens", "Marten", "Piet", "Silvan", "Tomas", "Ulric"],
             ["Aleit", "Brigit", "Clarine", "Dorota", "Greta", "Liesel", "Marit", "Odile", "Sabine", "Wendel"],
             ["Port Varen", "Saltgate", "Tollbridge", "Coinmere", "Lanternhaven"]),
    "outlaw": (["Brand", "Crow", "Dunstan", "Garrick", "Hob", "Jory", "Rook", "Wat"],
               ["Bess", "Dagny", "Kit", "Moll", "Nell", "Wren"],
               ["Blackfen", "Wolfhollow", "Gallows Wood", "Redmoor"]),
    "warden": (["Aeron", "Cael", "Dorran", "Fenwick", "Hale", "Lorcan", "Rowan", "Tamsin", "Weylin", "Yorick"],
               ["Briar", "Elowen", "Fern", "Hazel", "Ilse", "Linnet", "Maelis", "Sorrel", "Tansy", "Willow"],
               ["Thornwatch", "Mossgate", "Fernhold", "Oakwarden", "Greenhollow"]),
    "elf": (["Aelindor", "Caelith", "Eravon", "Faelar", "Ilythar", "Loraen", "Sylvaran", "Thaeron", "Vaeril", "Yrenith"],
            ["Aelira", "Caelwyn", "Elessia", "Faelith", "Ilyndra", "Liravel", "Naeris", "Sylwen", "Thaelia", "Ysolde"],
            ["Silverleaf", "Moonglade", "Starwood", "Dawnbough", "Mistvale"]),
    "halfling": (["Barnaby", "Cobb", "Fennick", "Jasper", "Hamlin", "Ned", "Ambrose", "Perrin", "Tolly", "Wilbur"],
                 ["Dulcie", "Clover", "Lettice", "Hettie", "Marigold", "Pansy", "Poppy", "Mabel", "Tilly", "Myrtle"],
                 ["Applecombe", "Bramblewick", "Buttermere", "Honeyhill", "Little Fennick", "Tumbledown"]),
    "dwarf": (["Bardrin", "Dolgrim", "Durgan", "Grunvar", "Haldor", "Korrim", "Morgrun", "Orvik", "Thorgar", "Ulfbrand"],
              ["Bruna", "Dagna", "Edda", "Gerda", "Helka", "Ingrun", "Kelda", "Runa", "Sigrun", "Thyra"],
              ["Ironhall", "Deepforge", "Stonehelm", "Hammerdeep", "Anvilgate"]),
    "gnome": (["Bimble", "Dabbin", "Fizzwick", "Gimbel", "Nackle", "Orryn", "Pemble", "Tinker", "Wizzle", "Zook"],
              ["Brissa", "Elsabee", "Fenna", "Lilli", "Nissa", "Pip", "Quilla", "Tibby", "Wynna", "Zanna"],
              ["Cogwhistle", "Sprocket Hollow", "Gearspring", "Tinkerdeep"]),
    "ogre": (["Brugg", "Gorm", "Hrok", "Mog", "Ruk", "Thrag", "Urb", "Zog"],
             ["Bruna", "Gerta", "Hulda", "Mogra", "Ruka", "Uda"],
             ["Bonepile", "Crag Den", "Gristle Hollow"]),
    "orc": (["Azgar", "Brokk", "Dushnak", "Gruvash", "Karg", "Mogrul", "Narzug", "Rukhash", "Thrak", "Urzog"],
            ["Agra", "Bashka", "Durza", "Ghorza", "Kesha", "Murga", "Rasha", "Shagra", "Uzga", "Yazra"],
            ["Skullridge", "Ashtusk", "Bloodmoor", "Redfang", "Cinder Camp"]),
    "goblin": (["Grik", "Nix", "Skab", "Snot", "Tikka", "Vex", "Wort", "Zib", "Krak", "Fitch"],
               ["Bix", "Mib", "Nuzza", "Rikka", "Skee", "Tuzz", "Vikka", "Zizz"],
               ["Ratholes", "Muckpit", "Sootwarren", "Grinning Burrow"]),
    "dragon": (["Ignarax", "Vorthagul", "Szarnoth"], ["Ysvarra", "Kaelthys", "Mirrathax"], ["Emberpeak", "Wyrmcrag", "Ashen Spire"]),
}
CULTURES = {
    "crown_village": dict(species="human", belt="heartland", names="crown", speech="plain", build_style="feudal", faith="dawn_church",
        values={"order": 0.4, "piety": 0.4, "kinship": 0.4, "honor": 0.3, "tradition": 0.3, "martial": 0.2, "freedom": -0.1},
        traditions=["daily_prayer", "festive_gatherings", "wedding_customs", "tourney", "oath_keeping", "hospitality"],
        rites={"coming_of_age": "temple_naming", "marriage": "hearth_wedding", "burial": "inter"},
        norms={"necromancy": "crime", "witchcraft": "suspect", "theft": "crime", "trespass": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="crime", divorce="frowned", dowry=True),
        peoples={"village": {"human": 0.9, "halfling": 0.04, "half_elf": 0.03, "dwarf": 0.03},
                 "town": {"human": 0.8, "halfling": 0.06, "dwarf": 0.06, "half_elf": 0.04, "gnome": 0.04},
                 "keep": {"human": 0.95, "dwarf": 0.05}, "monastery": {"human": 0.95, "half_elf": 0.05}, "default": {"human": 0.92, "halfling": 0.08}},
        welcome={"human": 1.0, "halfling": 0.8, "dwarf": 0.7, "gnome": 0.7, "half_elf": 0.65, "elf": 0.6, "half_orc": 0.35, "orc": 0.1, "goblin": 0.15, "ogre": 0.05, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.35, teach=["fire", "water", "earth", "air", "light", "life"], forbid=["death", "blood", "shadow"],
        food=["bread", "ale", "cheese", "meat", "apples"], gov="crown",
        ru=("королевская деревня", "Пахари короны: барщина в замке, приход Зари, ярмарка по праздникам и рыцарский турнир раз в год."),
        en=("crown village", "The crown's ploughmen: work days at the castle, a parish of the Dawn, fairs on feast days and a tourney once a year.")),
    "free_city": dict(species="human", belt="heartland", names="city", speech="eloquent", build_style="burgher", faith="dawn_church",
        values={"wealth": 0.6, "craft": 0.5, "learning": 0.3, "freedom": 0.3, "order": 0.2, "tradition": -0.1},
        traditions=["guild_charter", "haggling", "craft_pride", "festive_gatherings", "daily_prayer"],
        rites={"coming_of_age": "temple_naming", "marriage": "oath_binding", "burial": "inter"},
        norms={"necromancy": "crime", "witchcraft": "frowned", "theft": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="free", premarital="frowned", adultery="frowned", divorce="allowed", dowry=True),
        peoples={"town": {"human": 0.7, "halfling": 0.08, "dwarf": 0.08, "gnome": 0.06, "half_elf": 0.05, "half_orc": 0.03},
                 "default": {"human": 0.75, "halfling": 0.1, "dwarf": 0.1, "gnome": 0.05}},
        welcome={"human": 1.0, "halfling": 0.85, "dwarf": 0.85, "gnome": 0.85, "half_elf": 0.8, "elf": 0.75, "half_orc": 0.55, "orc": 0.3, "goblin": 0.3, "ogre": 0.15, "troll": 0.05, "dragon": 0.0},
        welcome_other=0.55, teach=["fire", "water", "earth", "air", "light", "metal", "life"], forbid=["death", "blood"],
        food=["bread", "ale", "cheese", "fish", "sausage"], gov="guild",
        ru=("вольный город", "Город гильдий и хартий: бургомистр, цеховой совет, рынок каждый день и деньги важнее крови."),
        en=("free city", "A city of guilds and charters: a burgomaster, a council of guilds, a market every day, and coin weighs more than blood.")),
    "outlaw_band": dict(species="human", belt="heartland", names="outlaw", speech="rough", build_style="feudal", faith="old_gods",
        values={"freedom": 0.7, "martial": 0.4, "order": -0.5, "wealth": 0.4, "hospitality": -0.3},
        traditions=["raiding", "storytelling", "oath_keeping"],
        rites={"coming_of_age": "first_theft", "marriage": "handfasting", "burial": "barrow"},
        norms={"theft": "clever", "raiding": "honored", "witchcraft": "allowed"},
        intimacy=dict(INTIMACY, marriage="free_union", courtship="free", premarital="allowed", adultery="frowned", divorce="allowed"),
        peoples={"default": {"human": 0.75, "half_orc": 0.12, "halfling": 0.05, "goblin": 0.04, "half_elf": 0.04}},
        welcome={"human": 0.8, "half_orc": 0.8, "goblin": 0.5, "halfling": 0.6, "half_elf": 0.7, "orc": 0.4, "dwarf": 0.5, "gnome": 0.4, "elf": 0.4, "ogre": 0.3, "troll": 0.1, "dragon": 0.0},
        welcome_other=0.6, teach=["fire", "shadow", "earth"], forbid=[], food=["meat", "ale", "bread"], gov="crown",
        ru=("вольница", "Лесные братья и беглые: живут засадой на большой дороге, делят добычу поровну и не помнят господ."),
        en=("outlaw band", "Woodland brothers and runaways: they live by ambush on the high road, share the take and remember no lords.")),
    "warden_lodge": dict(species="human", belt="greenwood", names="warden", speech="plain", build_style="timber", faith="green_circle",
        values={"nature": 0.7, "kinship": 0.4, "freedom": 0.3, "hospitality": 0.4, "tradition": 0.3},
        traditions=["hunt_honour", "druid_council", "spring_offerings", "storytelling", "hospitality"],
        rites={"coming_of_age": "naming_under_tree", "marriage": "handfasting", "burial": "barrow"},
        norms={"woodcutting": "frowned", "necromancy": "crime", "witchcraft": "allowed"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="free", premarital="allowed", adultery="frowned", divorce="allowed"),
        peoples={"village": {"human": 0.7, "half_elf": 0.2, "elf": 0.05, "halfling": 0.05}, "default": {"human": 0.7, "half_elf": 0.25, "elf": 0.05}},
        welcome={"human": 0.9, "half_elf": 1.0, "elf": 0.85, "halfling": 0.8, "dwarf": 0.6, "gnome": 0.6, "half_orc": 0.4, "orc": 0.1, "goblin": 0.1, "ogre": 0.05, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.45, teach=["life", "water", "earth", "air"], forbid=["death", "blood", "fire"],
        food=["berries", "honey", "meat", "mushrooms", "bread"], gov="forest_moot",
        ru=("лесная застава", "Стражи опушек и следопыты: охраняют лес и людей друг от друга, рубят только сухое и слушают друидов."),
        en=("warden lodge", "Edge-wardens and trackers: they guard the wood and the folk from each other, cut only deadwood and heed the druids.")),
    "elven_court": dict(species="elf", belt="greenwood", names="elf", speech="lilting", build_style="elven", faith="green_circle",
        values={"nature": 0.8, "learning": 0.5, "tradition": 0.6, "honor": 0.4, "hospitality": -0.3, "wealth": -0.2},
        traditions=["omen_reading", "storytelling", "spring_offerings", "festive_gatherings"],
        rites={"coming_of_age": "naming_under_tree", "marriage": "moon_vow", "burial": "return_to_spring"},
        norms={"woodcutting": "crime", "iron_in_grove": "frowned", "necromancy": "crime", "trespass": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="free", premarital="allowed", adultery="frowned", divorce="allowed"),
        peoples={"default": {"elf": 0.9, "half_elf": 0.1}},
        welcome={"elf": 1.0, "half_elf": 0.8, "human": 0.45, "halfling": 0.6, "gnome": 0.45, "dwarf": 0.3, "half_orc": 0.15, "orc": 0.0, "goblin": 0.0, "ogre": 0.0, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.2, teach=["life", "air", "water", "light"], forbid=["death", "blood", "shadow"],
        food=["berries", "honey", "vegetables"], avoid=["meat"], gov="sylvan",
        ru=("эльфийский двор", "Двор под кронами: долгая память, песни звёздам, строгий этикет и холод к короткоживущим чужакам."),
        en=("elven court", "A court beneath the boughs: a long memory, songs to the stars, strict manners and a coolness toward short-lived strangers.")),
    "dale_halflings": dict(species="halfling", belt="dales", names="halfling", speech="plain", build_style="burrow", faith="old_gods",
        values={"hospitality": 0.6, "kinship": 0.5, "tradition": 0.4, "nature": 0.3, "martial": -0.4, "freedom": 0.2},
        traditions=["festive_gatherings", "hospitality", "storytelling", "wedding_customs", "craft_pride"],
        rites={"coming_of_age": "first_furrow", "marriage": "hearth_wedding", "burial": "inter"},
        norms={"inhospitality": "crime", "theft": "crime", "necromancy": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="frowned", divorce="frowned", matchmaking=True),
        peoples={"village": {"halfling": 0.88, "human": 0.08, "gnome": 0.04}, "default": {"halfling": 0.9, "human": 0.1}},
        welcome={"halfling": 1.0, "human": 0.75, "gnome": 0.85, "dwarf": 0.7, "elf": 0.7, "half_elf": 0.7, "half_orc": 0.25, "orc": 0.05, "goblin": 0.05, "ogre": 0.0, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.4, teach=["life", "water", "earth"], forbid=["death", "blood", "shadow"],
        food=["bread", "ale", "cheese", "honey", "mushrooms", "apples"], gov="dale_moot",
        ru=("долы полуросликов", "Норы в холмах, сады и пивоварни: общий стол на всю улицу, староста с ярмарочного схода и споры о меже на сто лет."),
        en=("halfling dales", "Burrows in the hills, orchards and brewhouses: one long table for the whole lane, a reeve from the fair moot and boundary quarrels that last a century.")),
    "mountain_hold": dict(species="dwarf", belt="ironpeaks", names="dwarf", speech="blunt", build_style="dwarven", faith="stone_fathers",
        values={"craft": 0.8, "honor": 0.6, "kinship": 0.5, "tradition": 0.6, "wealth": 0.4, "freedom": -0.1},
        traditions=["forge_vigil", "ancestor_rites", "oath_keeping", "craft_pride", "rune_lore", "blood_feud"],
        rites={"coming_of_age": "first_forging", "marriage": "oath_binding", "burial": "entomb"},
        norms={"oathbreaking": "crime", "theft_from_forge": "crime", "tomb_robbing": "crime", "necromancy": "crime"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="frowned", adultery="crime", divorce="frowned", bride_price=True),
        peoples={"default": {"dwarf": 0.9, "gnome": 0.1}},
        welcome={"dwarf": 1.0, "gnome": 0.9, "human": 0.55, "halfling": 0.6, "half_elf": 0.4, "elf": 0.25, "half_orc": 0.2, "orc": 0.0, "goblin": 0.0, "ogre": 0.0, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.2, teach=["fire", "earth", "metal"], forbid=["death", "shadow"],
        food=["ale", "meat", "bread", "cheese"], gov="thane",
        ru=("горный чертог", "Чертог под горой: тан и совет старейшин, клятвы на наковальне, предки в каменных гробницах и слово, которое держат веками."),
        en=("mountain hold", "A hall beneath the mountain: a thane and a council of elders, oaths sworn on the anvil, ancestors in stone tombs and a word kept for centuries.")),
    "gnome_warren": dict(species="gnome", belt="ironpeaks", names="gnome", speech="squeaky", build_style="dwarven", faith="stone_fathers",
        values={"learning": 0.7, "craft": 0.6, "freedom": 0.3, "hospitality": 0.3, "tradition": -0.2},
        traditions=["craft_pride", "storytelling", "festive_gatherings", "haggling"],
        rites={"coming_of_age": "first_forging", "marriage": "handfasting", "burial": "entomb"},
        norms={"theft_from_forge": "crime", "necromancy": "frowned", "witchcraft": "allowed"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="free", premarital="allowed", adultery="frowned", divorce="allowed"),
        peoples={"default": {"gnome": 0.85, "dwarf": 0.1, "halfling": 0.05}},
        welcome={"gnome": 1.0, "dwarf": 0.9, "halfling": 0.85, "human": 0.7, "half_elf": 0.65, "elf": 0.6, "half_orc": 0.3, "orc": 0.05, "goblin": 0.1, "ogre": 0.0, "troll": 0.0, "dragon": 0.0},
        welcome_other=0.5, teach=["fire", "metal", "air", "light", "water"], forbid=["death"],
        food=["mushrooms", "cheese", "ale", "honey"], gov="thane",
        ru=("мастерские гномиков", "Тесные норы, полные шестерёнок, склянок и чертежей: спорят громко, изобретают каждый день, взрывают раз в неделю."),
        en=("gnome warren", "Cramped burrows full of cogs, flasks and drawings: loud arguments, a new invention every day and an explosion every week.")),
    "ogre_clan": dict(species="ogre", belt="ironpeaks", names="ogre", speech="growl", build_style="cave", faith="blood_storm",
        values={"martial": 0.6, "freedom": 0.5, "wealth": 0.3, "learning": -0.4, "hospitality": -0.4, "order": -0.3},
        traditions=["raiding", "hunt_honour", "festive_gatherings"],
        rites={"coming_of_age": "first_raid", "marriage": "bride_price", "burial": "expose"},
        norms={"raiding": "honored", "tribute": "owed", "theft": "clever"},
        intimacy=dict(INTIMACY, marriage="free_union", courtship="free", premarital="allowed", adultery="allowed", divorce="allowed"),
        peoples={"default": {"ogre": 0.75, "troll": 0.15, "goblin": 0.1}},
        welcome={"ogre": 1.0, "troll": 0.8, "goblin": 0.6, "orc": 0.55, "half_orc": 0.5, "human": 0.1, "dwarf": 0.0, "gnome": 0.0, "halfling": 0.05, "elf": 0.0, "half_elf": 0.05, "dragon": 0.2},
        welcome_other=0.15, teach=["earth", "fire"], forbid=[], food=["meat"], gov="horde",
        ru=("клан огров", "Огры и тролли в пещерах перевалов: берут дань с дорог, едят много и вождём зовут самого большого."),
        en=("ogre clan", "Ogres and trolls in the caves of the passes: they take toll from the roads, eat a great deal and call the biggest one chief.")),
    "orc_horde": dict(species="orc", belt="ashlands", names="orc", speech="rough", build_style="horde", faith="blood_storm",
        values={"martial": 0.7, "honor": 0.4, "freedom": 0.4, "kinship": 0.35, "learning": -0.2, "hospitality": -0.1},
        traditions=["raiding", "hunt_honour", "rite_of_passage", "blood_feud", "festive_gatherings", "storytelling"],
        rites={"coming_of_age": "first_blood", "marriage": "bride_price", "burial": "burn"},
        norms={"raiding": "honored", "oathbreaking": "crime", "tribute": "owed", "drunkenness": "allowed"},
        intimacy=dict(INTIMACY, marriage="monogamy", courtship="families", premarital="allowed", adultery="crime", divorce="allowed", bride_price=True),
        peoples={"orc_hold": {"orc": 0.82, "half_orc": 0.1, "goblin": 0.08}, "village": {"orc": 0.75, "half_orc": 0.15, "goblin": 0.1},
                 "default": {"orc": 0.85, "half_orc": 0.1, "goblin": 0.05}},
        welcome={"orc": 1.0, "half_orc": 0.9, "goblin": 0.6, "ogre": 0.6, "troll": 0.4, "human": 0.25, "half_elf": 0.15, "dwarf": 0.05, "gnome": 0.05, "halfling": 0.1, "elf": 0.0, "dragon": 0.2},
        welcome_other=0.25, teach=["fire", "blood", "earth"], forbid=["light"],
        food=["meat", "dried_meat", "ale"], gov="horde",
        ru=("орочья орда", "Кланы пепельных земель: вожак по силе, военный совет у костра, первая кровь в двенадцать и долгая память набегов."),
        en=("orc horde", "The clans of the ash lands: a chief by strength, a war council by the fire, first blood at twelve and a long memory of raids.")),
    "goblin_warren": dict(species="goblin", belt="ashlands", names="goblin", speech="squeaky", build_style="cave", faith="hungry_grin",
        values={"wealth": 0.6, "freedom": 0.5, "kinship": 0.3, "honor": -0.3, "order": -0.4, "hospitality": -0.4},
        traditions=["haggling", "raiding", "festive_gatherings"],
        rites={"coming_of_age": "first_theft", "marriage": "none", "burial": "devour" if False else "expose"},
        norms={"theft": "clever", "raiding": "honored", "witchcraft": "allowed", "tribute": "owed"},
        intimacy=dict(INTIMACY, marriage="free_union", courtship="free", premarital="allowed", adultery="allowed", divorce="allowed"),
        peoples={"default": {"goblin": 0.9, "orc": 0.05, "half_orc": 0.05}},
        welcome={"goblin": 1.0, "orc": 0.6, "half_orc": 0.55, "ogre": 0.5, "troll": 0.3, "human": 0.25, "halfling": 0.2, "gnome": 0.1, "dwarf": 0.0, "elf": 0.0, "half_elf": 0.15, "dragon": 0.3},
        welcome_other=0.3, teach=["shadow", "fire", "poison"], forbid=["light"],
        food=["meat", "mushrooms"], gov="horde",
        ru=("гоблинская нора", "Норы под пепельными холмами: торгуют всем, что плохо лежит, кланяются тому, кто сильнее, и хихикают вслед."),
        en=("goblin warren", "Burrows under the ash hills: they trade whatever lies loose, bow to whoever is stronger and snigger behind their backs.")),
    "wyrm_lair": dict(species="dragon", belt="ashlands", names="dragon", speech="grand", build_style="lair", faith="wyrm_hoard",
        values={"wealth": 0.9, "freedom": 0.7, "learning": 0.4, "hospitality": -0.6, "order": -0.2},
        traditions=["omen_reading"],
        rites={"coming_of_age": "first_flight", "marriage": "none", "burial": "sky"},
        norms={"tribute": "owed", "theft": "crime"},
        intimacy=dict(INTIMACY, marriage="none", courtship="free", premarital="allowed", adultery="allowed", divorce="allowed"),
        peoples={"default": {"dragon": 1.0}},
        welcome={"dragon": 0.5, "goblin": 0.3, "orc": 0.2, "ogre": 0.2, "troll": 0.1, "human": 0.05, "half_orc": 0.1, "dwarf": 0.0, "gnome": 0.0, "halfling": 0.0, "elf": 0.0, "half_elf": 0.0},
        welcome_other=0.0, teach=["fire", "air", "earth", "metal"], forbid=[], food=["meat"], gov="horde",
        ru=("логово змея", "Старый змей на вулкане и его сокровищница: всё, что блестит, принадлежит ему, а дань приносят сами."),
        en=("wyrm lair", "An old wyrm on the volcano and its hoard: everything that glitters is its own, and the tribute comes by itself.")),
}
for cid, c in CULTURES.items():
    m, f, places = NAMES[c["names"]]
    j = {"id": cid, "species": c["species"], "belt": c["belt"], "names": {"m": m, "f": f}, "speech": c["speech"],
         "build_style": c["build_style"], "teach_aspects": c["teach"], "forbid_aspects": c["forbid"], "norms": c["norms"],
         "intimacy": c["intimacy"], "peoples": c["peoples"], "welcome": c["welcome"], "welcome_other": c["welcome_other"],
         "faith": c["faith"], "values": c["values"], "traditions": c["traditions"], "rites": c["rites"],
         "food": {"likes": c["food"], "avoids": c.get("avoid", [])}, "place_names": places,
         "_doc": "LR-288: " + c["ru"][1], "desc": "culture.%s.desc" % cid}
    put("species/cultures/%s.json" % cid, j)
    loc("culture.%s.name" % cid, c["ru"][0], c["en"][0])
    loc("culture.%s.desc" % cid, c["ru"][1], c["en"][1])

# ru forms of the person names (the en text is the id itself)
RU_NAMES = {
    "Aldric": "Олдрик", "Anselm": "Ансельм", "Bertram": "Бертрам", "Cedric": "Седрик", "Edmund": "Эдмунд", "Godfrey": "Годфри",
    "Hugh": "Хью", "Osric": "Осрик", "Roland": "Роланд", "Walter": "Уолтер", "Gerard": "Жерар", "Tobin": "Тобин",
    "Adela": "Адела", "Beatrice": "Беатриса", "Cecily": "Сесили", "Edith": "Эдит", "Elinor": "Элинор", "Isolde": "Изольда",
    "Matilda": "Матильда", "Rosamund": "Розамунда", "Agnes": "Агнес", "Mirabel": "Мирабель", "Joan": "Джоан", "Avice": "Эвис",
    "Benedek": "Бенедек", "Corvin": "Корвин", "Dario": "Дарио", "Emeric": "Эмерик", "Lorens": "Лоренс", "Marten": "Мартен",
    "Piet": "Пит", "Silvan": "Сильван", "Tomas": "Томас", "Ulric": "Ульрик", "Aleit": "Алейт", "Brigit": "Бригит",
    "Clarine": "Кларина", "Dorota": "Дорота", "Greta": "Грета", "Liesel": "Лизель", "Marit": "Марит", "Odile": "Одиль",
    "Sabine": "Сабина", "Wendel": "Вендель", "Brand": "Бранд", "Crow": "Ворон", "Dunstan": "Данстан", "Garrick": "Гаррик",
    "Hob": "Хоб", "Jory": "Джори", "Rook": "Грач", "Wat": "Уот", "Bess": "Бесс", "Dagny": "Дагни", "Kit": "Кит", "Moll": "Молл",
    "Nell": "Нелл", "Wren": "Рен", "Aeron": "Эйрон", "Cael": "Кейл", "Dorran": "Дорран", "Fenwick": "Фенвик", "Hale": "Хейл",
    "Lorcan": "Лоркан", "Rowan": "Роуэн", "Tamsin": "Тамсин", "Weylin": "Вейлин", "Yorick": "Йорик", "Briar": "Брайар",
    "Elowen": "Элоуэн", "Fern": "Ферн", "Hazel": "Хейзел", "Ilse": "Ильза", "Linnet": "Линнет", "Maelis": "Маэлис",
    "Sorrel": "Соррел", "Tansy": "Тэнси", "Willow": "Уиллоу", "Aelindor": "Аэлиндор", "Caelith": "Кэлит", "Eravon": "Эравон",
    "Faelar": "Фаэлар", "Ilythar": "Илитар", "Loraen": "Лориэн", "Sylvaran": "Сильваран", "Thaeron": "Талион", "Vaeril": "Ваэрил",
    "Yrenith": "Иренит", "Aelira": "Аэлира", "Caelwyn": "Каладвен", "Elessia": "Элессия", "Faelith": "Фаэлит",
    "Ilyndra": "Илиндра", "Liravel": "Лираэль", "Naeris": "Наэрис", "Sylwen": "Сильвен", "Thaelia": "Таэлия", "Ysolde": "Изольда",
    "Barnaby": "Барнаби", "Cobb": "Кобб", "Fennick": "Фенник", "Jasper": "Джаспер", "Hamlin": "Майло", "Ned": "Нед", "Ambrose": "Одо",
    "Perrin": "Перрин", "Tolly": "Толли", "Wilbur": "Уилбур", "Dulcie": "Белла", "Clover": "Кловер", "Lettice": "Дейзи",
    "Hettie": "Хетти", "Marigold": "Мэриголд", "Pansy": "Пэнси", "Poppy": "Поппи", "Mabel": "Рози", "Tilly": "Тилли",
    "Myrtle": "Миртл", "Bardrin": "Бардрин", "Dolgrim": "Долгрим", "Durgan": "Дурган", "Grunvar": "Грунвар", "Haldor": "Халдор",
    "Korrim": "Корим", "Morgrun": "Моргрун", "Orvik": "Орвик", "Thorgar": "Торгар", "Ulfbrand": "Ульфбранд", "Bruna": "Бруна",
    "Dagna": "Дагна", "Edda": "Эдда", "Gerda": "Герда", "Helka": "Хелька", "Ingrun": "Ингрун", "Kelda": "Кельда", "Runa": "Руна",
    "Sigrun": "Сигрун", "Thyra": "Тира", "Bimble": "Бимбл", "Dabbin": "Даббин", "Fizzwick": "Физзвик", "Gimbel": "Гимбел",
    "Nackle": "Накл", "Orryn": "Оррин", "Pemble": "Пембл", "Tinker": "Тинкер", "Wizzle": "Уиззл", "Zook": "Зук", "Brissa": "Бри",
    "Elsabee": "Элливик", "Fenna": "Фенна", "Lilli": "Лилли", "Nissa": "Нисса", "Pip": "Пип", "Quilla": "Квилла",
    "Tibby": "Тибби", "Wynna": "Винна", "Zanna": "Занна", "Brugg": "Бругг", "Gorm": "Горм", "Hrok": "Хрок", "Mog": "Мог",
    "Ruk": "Рук", "Thrag": "Траг", "Urb": "Урб", "Zog": "Зог", "Gerta": "Герта", "Hulda": "Хульда", "Mogra": "Могра",
    "Ruka": "Рука", "Uda": "Уда", "Azgar": "Азгар", "Brokk": "Брокк", "Dushnak": "Душнак", "Gruvash": "Гришнар", "Karg": "Карг",
    "Mogrul": "Могрул", "Narzug": "Нарзуг", "Rukhash": "Рукаш", "Thrak": "Трак", "Urzog": "Урзог", "Agra": "Агра",
    "Bashka": "Башка", "Durza": "Дурза", "Ghorza": "Горза", "Kesha": "Кеша", "Murga": "Мурга", "Rasha": "Раша",
    "Shagra": "Шагра", "Uzga": "Узга", "Yazra": "Язра", "Grik": "Грик", "Nix": "Никс", "Skab": "Скаб", "Snot": "Снот",
    "Tikka": "Тикка", "Vex": "Векс", "Wort": "Ворт", "Zib": "Зиб", "Krak": "Крак", "Fitch": "Фитч", "Bix": "Бикс", "Mib": "Миб",
    "Nuzza": "Нузза", "Rikka": "Рикка", "Skee": "Ски", "Tuzz": "Тузз", "Vikka": "Викка", "Zizz": "Зизз",
    "Ignarax": "Игнаракс", "Vorthagul": "Вортагул", "Szarnoth": "Сзарнот", "Ysvarra": "Исварра", "Kaelthys": "Кэлтис",
    "Mirrathax": "Мирратакс",
}
for cid, c in CULTURES.items():
    m, f, _ = NAMES[c["names"]]
    for n in m + f:
        RU["name." + n] = RU_NAMES[n]

# --- faiths and gods ---------------------------------------------------------------------------
# a god: id, power, also, character (wrath mercy pride jealousy generosity cunning aloof), loves, hates, wants, epithet, ru, en
def god(gid, power, also, ch, loves, hates, wants, epi, ru, en, rivals=(), allies=(), phase=1):
    keys = ["wrath", "mercy", "pride", "jealousy", "generosity", "cunning", "aloof"]
    return dict(id=gid, power=power, also=list(also), character=dict(zip(keys, ch)), loves=list(loves), hates=list(hates),
                wants=list(wants), epithets=[epi[0]], rivals=list(rivals), allies=list(allies), phase=phase, _ru=ru, _en=en, _epi=epi)


GODS = {
    "heartland": [
        god("auren", "sun", ["healing"], [0.3, 0.7, 0.6, 0.4, 0.7, 0.1, 0.3], ["prayed", "rite", "helped", "gave_food"], ["necromancy", "lied"],
            ["bread", "honey"], ("radiant", "Лучезарный", "the Radiant"), "Аурен", "Auren", allies=["mertha"], rivals=["morrow"]),
        god("mertha", "healing", ["hearth"], [0.2, 0.9, 0.3, 0.2, 0.8, 0.2, 0.2], ["helped", "gave_food", "wedding"], ["attacked"],
            ["bread", "cheese"], ("merciful", "Милосердная", "the Merciful"), "Мерта", "Mertha", allies=["auren"]),
        god("valdris", "vengeance", ["war"], [0.8, 0.3, 0.7, 0.5, 0.3, 0.3, 0.4], ["oath", "judged", "duel"], ["lied", "stole"],
            ["meat"], ("judge", "Судия", "the Judge"), "Вальдрис", "Valdris"),
        god("torvan", "sky_storm", ["war"], [0.7, 0.4, 0.7, 0.5, 0.5, 0.2, 0.3], ["oath", "duel", "rite"], ["lied"],
            ["meat", "ale"], ("thunderer", "Громовой", "the Thunderer"), "Торван", "Torvan", rivals=["morrow"]),
        god("hedra", "harvest", ["love"], [0.4, 0.7, 0.3, 0.4, 0.8, 0.3, 0.2], ["gave_food", "wedding", "rite"], ["stole_food"],
            ["bread", "apples"], ("sheaf", "Снопоносица", "of the Sheaf"), "Хедра", "Hedra", allies=["orla"]),
        god("orla", "hearth", [], [0.3, 0.8, 0.3, 0.3, 0.8, 0.2, 0.2], ["gave_food", "sang_together", "wedding"], ["insulted_someone"],
            ["bread", "ale"], ("hearthkeeper", "Хранительница очага", "the Hearthkeeper"), "Орла", "Orla", allies=["hedra"]),
        god("morrow", "underworld", ["fate"], [0.4, 0.4, 0.5, 0.3, 0.3, 0.6, 0.8], ["buried", "told_stories"], ["necromancy"],
            ["candle", "bread"], ("ferryman", "Перевозчик", "the Ferryman"), "Морроу", "Morrow", rivals=["auren"]),
        god("senn", "road", ["wine"], [0.3, 0.5, 0.4, 0.3, 0.5, 0.9, 0.4], ["told_stories", "played_game", "good_chat"], [],
            ["ale", "coin"], ("wanderer", "Странник", "the Wanderer"), "Сенн", "Senn"),
    ],
    "greenwood": [
        god("hornwarden", "wild", ["moon_hunt"], [0.6, 0.4, 0.5, 0.4, 0.5, 0.4, 0.6], ["good_hunt", "rite"], ["necromancy"],
            ["meat", "honey"], ("antlered", "Рогатый", "the Antlered"), "Хорнвальд", "Hornwarden", allies=["silviel"]),
        god("silviel", "moon_hunt", ["love"], [0.4, 0.6, 0.5, 0.5, 0.5, 0.5, 0.6], ["good_hunt", "sang_together", "danced"], ["attacked_by_beast"],
            ["berries", "honey"], ("starlit", "Звёздная", "the Starlit"), "Сильвиэль", "Silviel", allies=["hornwarden"]),
        god("ysmer", "healing", ["harvest"], [0.2, 0.9, 0.3, 0.2, 0.8, 0.3, 0.4], ["helped", "gave_food"], ["attacked"],
            ["herbs", "honey"], ("greenhand", "Зеленорукий", "the Greenhand"), "Исмер", "Ysmer"),
    ],
    "ironpeaks": [
        god("durnhal", "forge", ["knowledge"], [0.6, 0.4, 0.8, 0.5, 0.5, 0.2, 0.4], ["made_tool", "oath", "rite"], ["lied", "stole"],
            ["iron_bar", "ale"], ("anvil", "Наковальня", "the Anvil"), "Дурнхал", "Durnhal", allies=["velda"]),
        god("velda", "underworld", ["hearth"], [0.4, 0.6, 0.5, 0.4, 0.5, 0.3, 0.6], ["buried", "told_stories", "rite"], ["necromancy"],
            ["ale", "bread"], ("tombmother", "Мать гробниц", "the Tomb-Mother"), "Вельда", "Velda", allies=["durnhal"]),
        god("borund", "fate", ["vengeance"], [0.7, 0.3, 0.6, 0.6, 0.3, 0.3, 0.7], ["oath", "judged"], ["lied", "disowned"],
            ["iron_bar"], ("oathkeeper", "Хранитель клятв", "the Keeper of Oaths"), "Борунд", "Borund"),
    ],
    "ashlands": [
        god("gorrakh", "war", ["sky_storm"], [0.9, 0.2, 0.8, 0.6, 0.4, 0.3, 0.3], ["duel", "won_contest", "rite"], ["surrendered"],
            ["meat"], ("redfang", "Красный клык", "the Red Fang"), "Горрах", "Gorrakh", rivals=["auren"]),
        god("uzgra", "vengeance", ["moon_hunt"], [0.8, 0.3, 0.6, 0.6, 0.3, 0.5, 0.5], ["good_hunt", "duel"], ["surrendered", "lied"],
            ["meat", "dried_meat"], ("bloodmoon", "Кровавая луна", "the Blood Moon"), "Узгра", "Uzgra", allies=["gorrakh"]),
        god("snikket", "road", ["wine"], [0.3, 0.4, 0.4, 0.5, 0.4, 1.0, 0.5], ["stole", "played_game", "good_chat"], ["refused"],
            ["coin", "meat"], ("grin", "Ухмылка", "the Grin"), "Сниккет", "Snikket"),
        god("ignar", "fate", ["forge"], [0.7, 0.2, 1.0, 0.8, 0.2, 0.6, 0.9], ["rite", "claimed"], ["stole"],
            ["coin", "iron_bar"], ("firstflame", "Первый огонь", "the First Flame"), "Игнар", "Ignar"),
    ],
}
FAITHS = {
    "dawn_church": dict(power="sun", kind="pantheon", liks={"heartland": ["auren", "mertha", "valdris"], "*": ["auren", "mertha", "valdris"]},
        values={"order": 0.4, "piety": 0.5, "honor": 0.3, "hospitality": 0.2, "tradition": 0.3},
        rites={"prayed": 0.04, "rite": 0.06, "fasted": 0.04, "wedding": 0.05, "buried": 0.05, "helped": 0.02, "gave_food": 0.01},
        sins={"stole": 0.05, "lied": 0.03, "necromancy": 0.3, "used_magic": 0.01, "executed": 0.02, "attacked": 0.02},
        days=[("dawnfeast", 10), ("lightday", 140), ("harvesthome", 205), ("vigil", 320)], burial="inter", clergy="priest",
        sacred=["shrine"], magic={"blessed": ["light", "life"], "forbidden": ["death", "blood", "shadow"]}, zeal=0.55, tolerance=0.3,
        goals={"pray": 0.12},
        ru=("Церковь Зари", "Храмы Лучезарного Аурена, Милосердной Мерты и Судии Вальдриса: колокол к заутрене, исповедь, святые дни и костёр для некромантов.",
            {"dawnfeast": "Праздник Зари", "lightday": "День Света", "harvesthome": "Дожинки", "vigil": "Долгое бдение"}),
        en=("the Church of the Dawn", "The temples of radiant Auren, merciful Mertha and Valdris the Judge: the bell for matins, confession, saints' days and a pyre for necromancers.",
            {"dawnfeast": "Dawnfeast", "lightday": "Lightday", "harvesthome": "Harvest Home", "vigil": "the Long Vigil"})),
    "old_gods": dict(power="hearth", kind="pantheon",
        liks={"heartland": ["orla", "hedra", "torvan", "morrow", "senn"], "dales": ["orla", "hedra", "senn"], "*": ["orla", "hedra", "torvan"]},
        values={"kinship": 0.4, "hospitality": 0.4, "tradition": 0.4, "nature": 0.2},
        rites={"prayed": 0.03, "rite": 0.05, "gave_food": 0.02, "wedding": 0.05, "buried": 0.05, "sang_together": 0.02, "told_stories": 0.01},
        sins={"stole_food": 0.04, "insulted_someone": 0.02, "necromancy": 0.2, "lied": 0.02},
        days=[("sowing", 25), ("midsummer", 135), ("harvest", 200), ("longnight", 315)], burial="inter", clergy="elder",
        sacred=["shrine"], magic={"blessed": ["life", "earth"], "forbidden": ["death"]}, zeal=0.25, tolerance=0.7,
        goals={"pray": 0.06, "socialize": 0.04},
        ru=("Старые боги", "Деревенская вера очага и поля: Орла у печи, Хедра в снопе, Торван в грозе, Морроу у переправы мёртвых и Сенн на дороге.",
            {"sowing": "Сев", "midsummer": "Середина лета", "harvest": "Жатва", "longnight": "Долгая ночь"}),
        en=("the Old Gods", "The village faith of hearth and field: Orla at the stove, Hedra in the sheaf, Torvan in the storm, Morrow at the crossing of the dead and Senn on the road.",
            {"sowing": "Sowing", "midsummer": "Midsummer", "harvest": "Harvest", "longnight": "the Long Night"})),
    "green_circle": dict(power="wild", kind="animism", liks={"greenwood": ["hornwarden", "silviel", "ysmer"], "*": ["hornwarden", "silviel", "ysmer"]},
        values={"nature": 0.7, "tradition": 0.3, "freedom": 0.2},
        rites={"rite": 0.06, "good_hunt": 0.03, "prayed": 0.03, "sang_together": 0.02, "danced": 0.02},
        sins={"necromancy": 0.3, "attacked_by_beast": 0.0, "used_magic": 0.0, "stole": 0.03},
        days=[("greening", 30), ("starsong", 140), ("leaffall", 215), ("deepwinter", 320)], burial="inter", clergy="warden",
        sacred=["shrine"], magic={"blessed": ["life", "water", "air"], "forbidden": ["death", "fire"]}, zeal=0.3, tolerance=0.5,
        goals={"pray": 0.08, "tend_garden": 0.05},
        ru=("Зелёный круг", "Вера друидов и эльфов: Рогатый хранит зверя, Звёздная ведёт охоту, Зеленорукий лечит. Лес не прощает лишнего топора.",
            {"greening": "Озеленье", "starsong": "Песнь звёзд", "leaffall": "Листопад", "deepwinter": "Глубокая зима"}),
        en=("the Green Circle", "The faith of druids and elves: the Antlered guards the beast, the Starlit leads the hunt, the Greenhand heals. The forest does not forgive a needless axe.",
            {"greening": "the Greening", "starsong": "Starsong", "leaffall": "Leaffall", "deepwinter": "Deepwinter"})),
    "stone_fathers": dict(power="forge", kind="ancestors", liks={"ironpeaks": ["durnhal", "velda", "borund"], "*": ["durnhal", "velda", "borund"]},
        values={"craft": 0.5, "kinship": 0.4, "honor": 0.4, "tradition": 0.5},
        rites={"made_tool": 0.03, "rite": 0.06, "buried": 0.06, "oath": 0.04, "told_stories": 0.02},
        sins={"lied": 0.04, "stole": 0.06, "necromancy": 0.3, "disowned": 0.05},
        days=[("forgefire", 20), ("ancestorday", 150), ("oathday", 240), ("stonesleep", 330)], burial="entomb", clergy="runekeeper",
        sacred=["forge", "shrine"], magic={"blessed": ["fire", "earth", "metal"], "forbidden": ["death", "shadow"]}, zeal=0.35, tolerance=0.3,
        goals={"pray": 0.06},
        ru=("Каменные праотцы", "Вера чертогов: Дурнхал-Наковальня даёт мастерство, Вельда хранит предков в камне, Борунд хранит данное слово.",
            {"forgefire": "Огонь горна", "ancestorday": "День предков", "oathday": "День клятв", "stonesleep": "Каменный сон"}),
        en=("the Stone Fathers", "The faith of the halls: Durnhal the Anvil grants skill, Velda keeps the ancestors in stone, Borund keeps every sworn word.",
            {"forgefire": "Forgefire", "ancestorday": "Ancestors' Day", "oathday": "Oathday", "stonesleep": "Stonesleep"})),
    "blood_storm": dict(power="war", kind="pantheon", liks={"ashlands": ["gorrakh", "uzgra"], "ironpeaks": ["gorrakh", "uzgra"], "*": ["gorrakh", "uzgra"]},
        values={"martial": 0.6, "honor": 0.3, "freedom": 0.3},
        rites={"duel": 0.04, "good_hunt": 0.03, "rite": 0.05, "won_contest": 0.03},
        sins={"surrendered": 0.08, "lied": 0.02, "necromancy": 0.1},
        days=[("bloodmoon", 60), ("warcall", 160), ("ashfeast", 260)], burial="burn", clergy="shaman",
        sacred=["shrine"], magic={"blessed": ["fire", "blood"], "forbidden": ["light"]}, zeal=0.45, tolerance=0.25,
        goals={"pray": 0.05},
        ru=("Кровавая буря", "Вера орд: Горрах Красный клык любит поединок и победу, Узгра Кровавая луна — охоту и месть. Сдавшийся проклят.",
            {"bloodmoon": "Кровавая луна", "warcall": "Зов войны", "ashfeast": "Пир пепла"}),
        en=("the Blood Storm", "The faith of the hordes: Gorrakh the Red Fang loves the duel and victory, Uzgra the Blood Moon the hunt and revenge. Who surrenders is cursed.",
            {"bloodmoon": "the Blood Moon", "warcall": "the War Call", "ashfeast": "the Ash Feast"})),
    "hungry_grin": dict(power="road", kind="cult", liks={"ashlands": ["snikket"], "*": ["snikket"]},
        values={"wealth": 0.5, "freedom": 0.4},
        rites={"played_game": 0.03, "good_chat": 0.02, "rite": 0.04},
        sins={"refused": 0.03, "necromancy": 0.05},
        days=[("grinday", 100), ("lootnight", 280)], burial="expose", clergy="shaman",
        sacred=["shrine"], magic={"blessed": ["shadow", "poison"], "forbidden": ["light"]}, zeal=0.2, tolerance=0.6,
        goals={"pray": 0.03, "offer_trade": 0.05},
        ru=("Голодная ухмылка", "Гоблинский культ Сниккета: удача ловкому, добыча шустрому, а глупому — урок.",
            {"grinday": "День ухмылки", "lootnight": "Ночь добычи"}),
        en=("the Hungry Grin", "The goblin cult of Snikket: luck to the quick, loot to the nimble and a lesson to the fool.",
            {"grinday": "Grin Day", "lootnight": "Loot Night"})),
    "wyrm_hoard": dict(power="fate", kind="self", liks={"ashlands": ["ignar"], "*": ["ignar"]},
        values={"wealth": 0.6, "freedom": 0.4},
        rites={"claimed": 0.05, "rite": 0.04},
        sins={"stole": 0.1},
        days=[("hoardday", 180)], burial="expose", clergy="none",
        sacred=["shrine"], magic={"blessed": ["fire"], "forbidden": []}, zeal=0.1, tolerance=0.2,
        goals={},
        ru=("Сокровищница змея", "Змеи чтут Игнара — Первый огонь, из которого вышли: своё золото, свою гордость и никого над собой.",
            {"hoardday": "День сокровищницы"}),
        en=("the Wyrm's Hoard", "Wyrms honour Ignar, the First Flame they came from: their gold, their pride and nobody above them.",
            {"hoardday": "Hoard Day"})),
}
# LR-297: the doctrines of every faith (content/culture/doctrines.json)
FAITH_DOCTRINES = {"blood_storm": {"violence": "glory_of_war", "cruelty": "pain_purifies", "wealth": "wealth_is_favor", "truth": "truth_sacred", "strangers": "unbelievers_are_prey", "pride": "pride_of_blood", "vengeance": "vengeance_duty", "flesh": "revelry", "dead": "honor_the_dead"}, "dawn_church": {"violence": "pacifism", "cruelty": "mercy", "wealth": "shared_bread", "truth": "truth_sacred", "strangers": "all_are_guests", "pride": "humility", "vengeance": "vengeance_duty", "flesh": "temperance", "dead": "honor_the_dead"}, "green_circle": {"violence": "just_war", "cruelty": "stern_justice", "wealth": "honest_gain", "truth": "cunning_honored", "strangers": "own_kind_first", "pride": "humility", "vengeance": "forgiveness", "flesh": "revelry", "dead": "honor_the_dead"}, "hungry_grin": {"violence": "glory_of_war", "cruelty": "pain_purifies", "wealth": "wealth_is_favor", "truth": "cunning_honored", "strangers": "unbelievers_are_prey", "pride": "humility", "vengeance": "forgiveness", "flesh": "revelry", "dead": "honor_the_dead"}, "old_gods": {"violence": "pacifism", "cruelty": "mercy", "wealth": "shared_bread", "truth": "truth_sacred", "strangers": "all_are_guests", "pride": "humility", "vengeance": "forgiveness", "flesh": "revelry", "dead": "honor_the_dead"}, "stone_fathers": {"violence": "just_war", "cruelty": "stern_justice", "wealth": "honest_gain", "truth": "truth_sacred", "strangers": "own_kind_first", "pride": "pride_of_blood", "vengeance": "vengeance_duty", "flesh": "temperance", "dead": "honor_the_dead"}, "wyrm_hoard": {"violence": "glory_of_war", "cruelty": "stern_justice", "wealth": "wealth_is_favor", "truth": "cunning_honored", "strangers": "own_kind_first", "pride": "humility", "vengeance": "forgiveness", "flesh": "revelry", "dead": "honor_the_dead"}}
for fid, f in FAITHS.items():
    j = {"id": fid, "_doc": "LR-288: вера сеттинга фэнтези (формат content/culture/religions, LR-155/169).", "power": f["power"],
         "liks": f["liks"], "kind": f["kind"], "values": f["values"], "rites": f["rites"], "sins": f["sins"],
         "holy_days": [{"id": d, "day": n} for d, n in f["days"]], "burial": f["burial"], "clergy": f["clergy"],
         "sacred": f["sacred"], "magic": f["magic"], "zeal": f["zeal"], "tolerance": f["tolerance"], "goals": f["goals"]}
    if FAITH_DOCTRINES.get(fid):
        j["doctrines"] = FAITH_DOCTRINES[fid]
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
    put("pantheon/liks/%s.json" % bid, {"_doc": "LR-288: лики Сил пояса %s сеттинга фэнтези (формат content/pantheon/liks)." % bid,
                                        "belt": bid, "liks": out})

# the cults' rites (content/culture/rites): the same rites, served to the gods and faiths of the age
RITES = {"fate": (["borund", "ignar"], ["stone_fathers", "wyrm_hoard"]), "forge": (["durnhal"], ["stone_fathers"]),
         "harvest": (["hedra"], ["old_gods"]), "healing_trance": (["mertha", "ysmer"], ["dawn_church", "green_circle"]),
         "hearth": (["orla"], ["old_gods"]), "knowledge": (["durnhal"], ["stone_fathers"]), "love": (["hedra", "silviel"], ["old_gods", "green_circle"]),
         "moon_hunt": (["silviel", "uzgra"], ["green_circle", "blood_storm"]), "road": (["senn", "snikket"], ["old_gods", "hungry_grin"]),
         "sky": (["torvan"], ["old_gods"]), "sun": (["auren"], ["dawn_church"]), "underworld": (["morrow", "velda"], ["old_gods", "stone_fathers"]),
         "war": (["gorrakh", "valdris"], ["blood_storm", "dawn_church"]), "wild": (["hornwarden"], ["green_circle"])}
for grp, (liks, faiths) in RITES.items():
    put("culture/rites/%s.json" % grp, {"_merge": True, "liks": liks, "faiths": faiths})
put("pantheon/rules.json", {"_merge": True, "belts": ALL_BELTS})

# --- government ----------------------------------------------------------------------------------
GOVS = {
    "crown": dict(belts=["heartland", "dales"], default=True, sphere=["fields"], decree=["store", "feast", "militia"], custom={"militia": 3},
                  children="sons", majority=16,
                  ru=dict(gov_type="лорд · совет · сход", about="Лорд держит землю от короны и судит; совет рыцарей и старост советует, сход крестьян собирают редко.",
                          ruler="Лорд", council="Совет рыцарей", assembly="Сход", water="колодец", custom="Обычай: ополчение созывает лорд",
                          offices=["Виллан", "Староста", "Рыцарь", "Лорд"], law="Наследует старший сын; вдова или дядя опекают малолетнего до шестнадцати.",
                          funeral="Отпевание в храме и могила у церкви"),
                  en=dict(gov_type="lord · council · moot", about="The lord holds the land of the crown and judges; a council of knights and reeves advises, the peasants' moot meets seldom.",
                          ruler="Lord", council="Council of Knights", assembly="Moot", water="well", custom="Custom: the lord calls the levy",
                          offices=["Villein", "Reeve", "Knight", "Lord"], law="The eldest son inherits; the widow or an uncle guards a minor until sixteen.",
                          funeral="A requiem in the temple and a grave by the church")),
    "guild": dict(belts=[], sphere=["store"], decree=["store", "feast"], custom={"feast": 2}, children="all", majority=16,
                  ru=dict(gov_type="бургомистр · цеховой совет · сход горожан", about="Бургомистра выбирают цехи; совет мастеров решает пошлины и стены, сход горожан утверждает хартию.",
                          ruler="Бургомистр", council="Цеховой совет", assembly="Сход горожан", water="фонтан", custom="Обычай: пошлины решает цеховой совет",
                          offices=["Подмастерье", "Мастер", "Цехмейстер", "Бургомистр"], law="Дело наследуют дети поровну; гильдия опекает сирот мастера.",
                          funeral="Похороны с цеховым знаменем"),
                  en=dict(gov_type="burgomaster · guild council · burghers' assembly", about="The guilds choose the burgomaster; the council of masters sets tolls and walls, the burghers' assembly confirms the charter.",
                          ruler="Burgomaster", council="Guild Council", assembly="Burghers' Assembly", water="fountain", custom="Custom: tolls are the guild council's",
                          offices=["Journeyman", "Master", "Guildmaster", "Burgomaster"], law="Children inherit the trade equally; the guild guards a master's orphans.",
                          funeral="A burial under the guild banner")),
    "forest_moot": dict(belts=["greenwood"], sphere=["fields", "graze"], decree=["militia", "feast"], custom={"militia": 4}, children="all", majority=16,
                  ru=dict(gov_type="старший страж · круг друидов · сход", about="Старшего стража выбирает сход; круг друидов говорит, что лесу можно, а что нельзя.",
                          ruler="Старший страж", council="Круг друидов", assembly="Лесной сход", water="родник", custom="Обычай: рубку решает круг друидов",
                          offices=["Лесовик", "Следопыт", "Страж", "Старший страж"], law="Наследует старший ребёнок; сход назначает опекуна.",
                          funeral="Курган под старым деревом"),
                  en=dict(gov_type="chief warden · druids' circle · moot", about="The moot chooses the chief warden; the druids' circle says what the forest allows.",
                          ruler="Chief Warden", council="Druids' Circle", assembly="Forest Moot", water="spring", custom="Custom: felling is the druids' to allow",
                          offices=["Woodsman", "Tracker", "Warden", "Chief Warden"], law="The eldest child inherits; the moot names a guardian.",
                          funeral="A barrow beneath an old tree")),
    "sylvan": dict(belts=[], sphere=["fields"], decree=["feast"], custom={"feast": 3}, children="all", majority=50,
                  ru=dict(gov_type="владыка · совет старейших", about="Владыка или владычица правит веками; совет старейших помнит каждое решение со времён их прадедов.",
                          ruler="Владыка", council="Совет старейших", assembly=None, water="лунный ручей", custom="Обычай: праздники звёзд назначает владыка",
                          offices=["Эльф", "Певец", "Старейший", "Владыка"], law="Наследует названный владыкой, иначе старший ребёнок; совет опекает до полувека.",
                          funeral="Возвращение к роднику"),
                  en=dict(gov_type="liege · council of eldest", about="A liege lord or lady rules for ages; the council of the eldest remembers every ruling since their great-grandsires.",
                          ruler="Liege", council="Council of the Eldest", assembly=None, water="moon brook", custom="Custom: the liege sets the star feasts",
                          offices=["Elf", "Singer", "Eldest", "Liege"], law="The one the liege names inherits, else the eldest child; the council guards them until fifty.",
                          funeral="A return to the spring")),
    "dale_moot": dict(belts=[], sphere=["fields", "store"], decree=["feast", "store"], custom={"feast": 4}, children="all", majority=33,
                  ru=dict(gov_type="староста · старейшины · ярмарочный сход", about="Старосту тянут жребием из семей долов на осенней ярмарке; старейшины следят за межой и праздниками.",
                          ruler="Мэр", council="Старейшины", assembly="Ярмарочный сход", water="колодец", custom="Обычай: праздники решает сход",
                          offices=["Сосед", "Хозяин", "Старейшина", "Мэр"], law="Нору и сад наследуют дети поровну, по завещанию; родня опекает младших.",
                          funeral="Могила в саду под яблоней"),
                  en=dict(gov_type="reeve · elders · fair moot", about="The reeve is drawn by lot from the dale families at the autumn fair; the elders watch the boundaries and the feasts.",
                          ruler="Mayor", council="Elders", assembly="Fair Moot", water="well", custom="Custom: feasts are the moot's",
                          offices=["Neighbour", "Householder", "Elder", "Mayor"], law="Children share the burrow and garden by the will; kin guard the young.",
                          funeral="A grave in the orchard under an apple tree")),
    "thane": dict(belts=["ironpeaks"], sphere=["store"], decree=["militia", "store"], custom={"militia": 2}, children="sons", majority=50,
                  ru=dict(gov_type="тан · совет старейшин · сход клана", about="Тан ведёт чертог и войну; совет старейшин хранит клятвы и родословные, сход клана созывают при беде.",
                          ruler="Тан", council="Совет старейшин", assembly="Сход клана", water="подземный источник", custom="Обычай: войну решает совет старейшин",
                          offices=["Подгорник", "Мастер", "Старейшина", "Тан"], law="Наследует старший сын; брат тана правит до полувека наследника.",
                          funeral="Каменная гробница в глубине"),
                  en=dict(gov_type="thane · elders · clan moot", about="The thane leads the hall and the war; the elders keep the oaths and the lineages, the clan moot meets in need.",
                          ruler="Thane", council="Council of Elders", assembly="Clan Moot", water="deep spring", custom="Custom: war is the elders' to decide",
                          offices=["Delver", "Master", "Elder", "Thane"], law="The eldest son inherits; the thane's brother rules until the heir is fifty.",
                          funeral="A stone tomb in the deep")),
    "horde": dict(belts=["ashlands"], sphere=["graze"], decree=["militia", "feast"], custom={"militia": 5}, children="sons", majority=14,
                  ru=dict(gov_type="вожак · военный совет · круг", about="Вожаком становится сильнейший; военный совет у костра делит набег, круг воинов решает спор поединком.",
                          ruler="Вожак", council="Военный совет", assembly="Круг воинов", water="колодец", custom="Обычай: набег решает вожак",
                          offices=["Воин", "Десятник", "Сотник", "Вожак"], law="Наследует сильнейший из сыновей; брат вожака держит орду, пока тот не вырастет.",
                          funeral="Погребальный костёр"),
                  en=dict(gov_type="chief · war council · ring", about="The strongest becomes chief; the war council by the fire shares out the raid, the ring of warriors settles a quarrel by duel.",
                          ruler="Chief", council="War Council", assembly="Ring of Warriors", water="well", custom="Custom: the raid is the chief's to call",
                          offices=["Warrior", "Tenman", "Hundredman", "Chief"], law="The strongest son inherits; the chief's brother holds the horde until he is grown.",
                          funeral="A funeral pyre")),
}
# LR-287: the canon of each government out of the components of content/culture/orders.json
GOV_ORDERS = {
    "crown": dict(rule="king", succession="eldest_son", council="nobles", assembly="heads", law_theft="punish", law_murder="exile"),
    "guild": dict(rule="council", succession="equal_heirs", council="nobles", assembly="free", law_theft="punish", law_murder="blood_price"),
    "forest_moot": dict(rule="chief", succession="elective_kin", council="priests", assembly="free", law_theft="blood_price", law_murder="blood_price"),
    "sylvan": dict(rule="king", succession="eldest_son", council="elders", assembly="none", law_theft="exile", law_murder="exile"),
    "dale_moot": dict(rule="assembly", succession="equal_heirs", council="elders", assembly="heads", law_theft="blood_price", law_murder="blood_price"),
    "thane": dict(rule="chief", succession="eldest_son", council="elders", assembly="warriors", law_theft="blood_price", law_murder="feud"),
    "horde": dict(rule="war_chief", succession="elective_kin", council="nobles", assembly="warriors", law_theft="blood_price", law_murder="feud"),
}
for gid, g in GOVS.items():
    pre = "gov.%s." % gid
    j = {"_doc": "LR-288: правление сеттинга фэнтези (формат content/culture/government, LR-186).", "kind": "government", "id": gid,
         "belts": g["belts"], "cultures": [c for c, d in CULTURES.items() if d["gov"] == gid and d["belt"] not in g["belts"]],
         "gov_type": pre + "gov_type", "about": pre + "about", "ruler": pre + "ruler", "council": pre + "council",
         "assembly": pre + "assembly" if g["ru"]["assembly"] else None, "offices": [pre + "office%d" % i for i in range(4)],
         "sphere": g["sphere"], "decree": g["decree"], "locks": [], "water": pre + "water", "custom": g["custom"], "custom_why": pre + "custom",
         "succession": {"id": gid, "law": "gov.succ.law." + gid, "order": ["named", "children", "spouse", "siblings", "kin"],
                        "children": g["children"], "minors": True, "majority": g["majority"],
                        "regent": ["mother", "widow", "uncle", "eldest_kin"], "funeral": "gov.succ.funeral." + gid,
                        "council": {"pass": 0.5, "size": 7, "law": 0.3, "custom": -0.3, "adult": 0.1, "minor": -0.15, "affinity": 0.6, "respect": 0.4},
                        "custom_hurt": 0.15}}
    j["orders"] = dict(GOV_ORDERS[gid], lineage="patrilineal", residence="patrilocal")   # LR-287
    if g.get("default"):
        j["default"] = True
    put("culture/government/%s.json" % gid, j)
    for lang, d in (("ru", g["ru"]), ("en", g["en"])):
        tgt = RU if lang == "ru" else EN
        for k in ("gov_type", "about", "ruler", "council", "water", "custom"):
            tgt[pre + k] = d[k]
        if d["assembly"]:
            tgt[pre + "assembly"] = d["assembly"]
        for i, o in enumerate(d["offices"]):
            tgt[pre + "office%d" % i] = o
        tgt["gov.succ.law." + gid] = d["law"]
        tgt["gov.succ.funeral." + gid] = d["funeral"]

# --- traditions (two of the age) ---------------------------------------------------------------------
put("culture/traditions.json", {"_merge": True, "traditions": [
    {"id": "tourney", "kind": "festival", "practice": ["won_contest", "duel", "played_game"], "goals": {"have_fun": 0.06},
     "values": {"honor": 0.15, "martial": 0.15}, "trait_views": {"brave": 0.3, "proud": 0.2, "cowardly": -0.3}},
    {"id": "guild_charter", "kind": "law", "practice": ["made_tool", "made_clothes", "judged"], "goals": {"offer_trade": 0.05},
     "values": {"craft": 0.2, "order": 0.15, "wealth": 0.1}, "moodlet": "kept_custom",
     "trait_views": {"diligent": 0.3, "honest": 0.1, "lazy": -0.2}}]})
loc("culture.trad.tourney.name", "Турнир", "Tourney")
loc("culture.trad.tourney.desc", "Поединки и игры ради чести на праздник.", "Jousts and games for honour on feast days.")
loc("culture.trad.guild_charter.name", "Цеховая хартия", "Guild charter")
loc("culture.trad.guild_charter.desc", "Мастер держит слово цеха: мера, цена и клеймо.", "A master keeps the guild's word: measure, price and mark.")

# --- the world map, bestiary, history ----------------------------------------------------------------
put("ai/worldmap.json", {"_merge": True, "terrain": {"pulls": [
    {"belt": "ironpeaks", "h": 0.8, "m": 0.45, "radius_km": 45, "weight": 0.55, "_doc": "LR-288: Железные пики"},
    {"belt": "ashlands", "h": 0.5, "m": 0.15, "radius_km": 50, "weight": 0.55, "_doc": "LR-288: Пепельные пустоши"},
    {"belt": "greenwood", "m": 0.78, "radius_km": 45, "weight": 0.55, "_doc": "LR-288: Вечнолесье"},
    {"belt": "heartland", "h": 0.5, "m": 0.45, "radius_km": 45, "weight": 0.3},
    {"belt": "dales", "h": 0.58, "m": 0.5, "radius_km": 35, "weight": 0.4},
    {"culture": "mountain_hold", "h": 0.86, "radius_km": 9, "weight": 0.9},
    {"culture": "gnome_warren", "h": 0.72, "radius_km": 6, "weight": 0.6},
    {"culture": "ogre_clan", "h": 0.8, "radius_km": 6, "weight": 0.7},
    {"institution": "lair", "h": 0.92, "radius_km": 8, "weight": 0.95, "_doc": "логово змея на пике"},
    {"culture": "elven_court", "m": 0.85, "radius_km": 8, "weight": 0.85},
    {"culture": "dale_halflings", "h": 0.6, "m": 0.55, "radius_km": 6, "weight": 0.6},
    {"culture": "orc_horde", "h": 0.5, "m": 0.2, "radius_km": 8, "weight": 0.6}]},
    "poi": {"kinds": [{"id": "mine", "near_culture": "mountain_hold"}]}})

CREATURE_BELTS = {"basilisk": ["ashlands"], "cave_spider": ["ironpeaks", "greenwood"], "chimera": ["ashlands"],
                  "draugr": ["ironpeaks"], "drowner": ["heartland", "greenwood", "dales"], "griffin": ["ironpeaks", "dales"],
                  "harpy": ["ironpeaks", "ashlands"], "hydra": ["greenwood"], "manticore": ["ashlands"], "mummy": ["ashlands"],
                  "shade": ["heartland", "dales"], "upyr": ["heartland"], "varg": ["greenwood", "ironpeaks", "ashlands"]}
for cr, bl in CREATURE_BELTS.items():
    put("creatures/%s.json" % cr, {"_merge": True, "mythic": {"belts": bl}})
put("creatures/_bestiary.json", {"_doc": "LR-288: пояса бестиария сеттинга фэнтези.", "belts": ALL_BELTS,
                                 "default_belt": "heartland", "belt_of_culture": {}})

hist = base("history/cultures.json")
mk = hist["kits"]
KIT_FROM = {"heartland": "forest", "greenwood": "forest", "dales": "forest", "ironpeaks": "north", "ashlands": "steppe"}
SYL = {
    "heartland": dict(onset=[["al", "ал"], ["ber", "бер"], ["ed", "эд"], ["gun", "гун"], ["hal", "хал"], ["ald", "альд"], ["ros", "рос"], ["wil", "вил"],
                             ["ger", "гер"], ["os", "ос"], ["ric", "рик"], ["mar", "мар"], ["bran", "бран"], ["cor", "кор"], ["leo", "лео"], ["rol", "рол"]],
                      end_m=[["ric", "рик"], ["bert", "берт"], ["win", "вин"], ["mund", "мунд"], ["ard", "ард"], ["wald", "вальд"], ["mer", "мер"]],
                      end_f=[["a", "а"], ["ine", "ина"], ["wen", "вен"], ["ild", "ильда"], ["ith", "ит"], ["elle", "ель"]],
                      house=[["ford", "форды"], ["ley", "ли"], ["ton", "тоны"], ["wick", "вики"], ["mere", "миры"]],
                      place=[["ford", "форд"], ["bury", "бери"], ["ham", "хэм"], ["wick", "вик"], ["stead", "стед"]]),
    "greenwood": dict(onset=[["ae", "аэ"], ["cal", "кал"], ["el", "эл"], ["fae", "фаэ"], ["il", "ил"], ["lor", "лор"], ["syl", "сил"], ["thal", "тал"]],
                      end_m=[["ion", "ион"], ["ar", "ар"], ["ith", "ит"], ["or", "ор"], ["an", "ан"]],
                      end_f=[["iel", "иэль"], ["wen", "вен"], ["ia", "ия"], ["ira", "ира"], ["is", "ис"]],
                      house=[["leaf", "листы"], ["brook", "бруки"], ["vale", "вейлы"]],
                      place=[["glade", "глейд"], ["wood", "вуд"], ["dell", "делл"]]),
    "dales": dict(onset=[["bar", "бар"], ["cob", "коб"], ["fen", "фен"], ["mil", "мил"], ["per", "пер"], ["tol", "тол"], ["pop", "поп"], ["ros", "роз"]],
                  end_m=[["o", "о"], ["by", "би"], ["wick", "вик"], ["ly", "ли"], ["nick", "ник"]],
                  end_f=[["y", "и"], ["ie", "и"], ["a", "а"], ["ella", "елла"]],
                  house=[["bottom", "боттомы"], ["burrow", "барроу"], ["foot", "футы"], ["leaf", "лифы"]],
                  place=[["combe", "комб"], ["hollow", "холлоу"], ["wick", "вик"], ["bury", "бери"]]),
    "ironpeaks": dict(onset=[["bar", "бар"], ["dol", "дол"], ["dur", "дур"], ["grun", "грун"], ["hal", "хал"], ["kor", "кор"], ["mor", "мор"], ["thor", "тор"]],
                      end_m=[["in", "ин"], ["grim", "грим"], ["gan", "ган"], ["var", "вар"], ["dor", "дор"], ["rik", "рик"]],
                      end_f=[["a", "а"], ["na", "на"], ["da", "да"], ["run", "рун"], ["ka", "ка"]],
                      house=[["helm", "хельмы"], ["forge", "форжи"], ["stone", "стоуны"], ["hammer", "хаммеры"]],
                      place=[["hall", "холл"], ["deep", "дип"], ["gate", "гейт"], ["helm", "хельм"]]),
    "ashlands": dict(onset=[["az", "аз"], ["brok", "брок"], ["dush", "душ"], ["grish", "гриш"], ["karg", "карг"], ["mog", "мог"], ["nar", "нар"], ["thrak", "трак"]],
                     end_m=[["gar", "гар"], ["nak", "нак"], ["rul", "рул"], ["zug", "зуг"], ["ash", "аш"], ["zog", "зог"]],
                     end_f=[["a", "а"], ["ka", "ка"], ["za", "за"], ["ra", "ра"], ["ga", "га"]],
                     house=[["fang", "клыки"], ["skull", "черепа"], ["tusk", "бивни"]],
                     place=[["moor", "мур"], ["ridge", "ридж"], ["pit", "пит"]]),
}
kits = {}
for bid, src in KIT_FROM.items():
    k = copy.deepcopy(mk[src])
    s = SYL[bid]
    k["names"] = {"onset": s["onset"], "mid": [["e", "е"], ["a", "а"], ["i", "и"], ["o", "о"]], "end_m": s["end_m"], "end_f": s["end_f"],
                  "house": s["house"], "place": s["place"], "mid_chance": 0.25}
    kits[bid] = k
kits["heartland"]["norms"] = dict(kits["heartland"].get("norms", {}), succession="eldest_son", punish_theft="punish")
# LR-287: with no historic orders the peoples of a belt start with these (values, customs, orders)
PROTO = {
    "heartland": dict(values={"kinship": 0.2, "piety": 0.15}, traditions=["hospitality"], orders=dict(rule="elders", succession="eldest_son")),
    "greenwood": dict(values={"nature": 0.3, "freedom": 0.15}, traditions=["ancestor_rites"], orders=dict(rule="elders", succession="elective_kin")),
    "dales": dict(values={"hospitality": 0.25, "kinship": 0.2}, traditions=["festive_gatherings"], orders=dict(rule="elders", succession="equal_heirs")),
    "ironpeaks": dict(values={"craft": 0.25, "tradition": 0.2}, traditions=["craft_pride"], orders=dict(rule="elders", succession="seniority")),
    "ashlands": dict(values={"martial": 0.3, "freedom": 0.15}, traditions=["raiding"], orders=dict(rule="war_chief", succession="elective_kin")),
}
for bid, pr in PROTO.items():
    pr["orders"] = dict(pr["orders"], law_theft="blood_price", law_murder="feud", lineage="patrilineal", residence="patrilocal")
    kits[bid]["proto"] = pr
hist_f = {k: v for k, v in hist.items() if k not in ("kits", "overrides")}
hist_f["_doc"] = "LR-288: культуры предыстории сеттинга фэнтези (формат content/history/cultures.json; наборы kits по поясам фэнтези)."
hist_f["kits"] = kits
hist_f["overrides"] = {"free_city": {"norms": {"punish_theft": "punish"}}, "orc_horde": {"norms": {"succession": "elective_kin", "feud_tolerance": 0.7}},
                       "mountain_hold": {"norms": {"feud_tolerance": 0.7}}}
put("history/cultures.json", hist_f)
hw = base("history/world.json")
hw["_doc"] = "LR-288: мир предыстории сеттинга фэнтези (формат content/history/world.json)."
hw["history"]["cultures"] = ["crown_village", "dale_halflings"]
hw["history"]["start_settlements"] = [{"culture": "crown_village", "founders": 4}, {"culture": "crown_village", "founders": 3},
                                      {"culture": "dale_halflings", "founders": 3}]
put("history/world.json", hw)
hp = base("history/presets.json")
hp["presets"]["border"]["history.start_settlements"] = [{"culture": "crown_village", "founders": 4}, {"culture": "warden_lodge", "founders": 4}]
# LR-299: the big world of several states, with the peoples of this setting
hp["presets"]["realms"]["history.cultures"] = ["crown_village", "mountain_hold", "orc_horde"]
hp["presets"]["realms"]["history.start_settlements"] = [{"culture": c, "founders": f} for c in ("crown_village", "mountain_hold", "orc_horde")
                                                        for f in (4, 4, 3, 3, 3, 3)]
put("history/presets.json", hp)

# --- regional things: the age's metal, clothes, arms ------------------------------------------------
ITEMS = [
    # id, tags, value, warmth/None, gear (kg, size, wear), ru forms (nom, gen, g), en
    ("steel_bar", ["metal", "craft_raw", "trade_good"], 8, None, (1.0, [1, 1], None), ("стальной брусок", "стального бруска", "m"), "steel bar", {"material": "steel", "stack": 20}),
    ("kirtle", ["clothing"], 7, 0.3, (0.6, [2, 2], {"slot": "torso", "layer": "cloth", "bulk": 1}), ("котта", "котты", "f"), "kirtle", {}),
    ("surcoat", ["clothing"], 9, 0.2, (0.7, [2, 2], {"slot": "torso", "layer": "over", "bulk": 1}), ("сюрко", "сюрко", "n"), "surcoat", {}),
    ("hooded_cloak", ["clothing"], 8, 0.4, (1.2, [2, 2], {"slot": "back", "layer": "cloak", "bulk": 1}), ("плащ с капюшоном", "плаща с капюшоном", "m"), "hooded cloak", {}),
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
    "heartland": ["kirtle", "surcoat", "hooded_cloak", "plate_armour", "great_helm", "kite_shield", "longsword", "warhammer", "halberd", "candle",
                  "holy_symbol", "steel_bar", "iron_bar", "mail_shirt", "gambeson", "bread", "ale", "cheese"],
    "greenwood": ["hooded_cloak", "longbow", "short_bow", "dagger", "spear", "honey", "berries", "candle"],
    "dales": ["kirtle", "hooded_cloak", "ale", "cheese", "bread", "honey", "candle"],
    "ironpeaks": ["warhammer", "great_helm", "mail_shirt", "steel_bar", "iron_bar", "axe", "ale", "holy_symbol"],
    "ashlands": ["axe", "spear", "dagger", "round_shield", "iron_bar", "dried_meat"],
}
CLOTHES = {
    "heartland": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1}, "f": {"kirtle": 1, "boots": 1, "belt": 1}, "child": {"tunic": 1}},
    "greenwood": {"m": {"tunic": 1, "trousers": 1, "soft_boots": 1, "hooded_cloak": 1}, "f": {"tunic": 1, "trousers": 1, "soft_boots": 1, "hooded_cloak": 1}, "child": {"tunic": 1}},
    "dales": {"m": {"tunic": 1, "trousers": 1, "belt": 1}, "f": {"kirtle": 1, "belt": 1}, "child": {"tunic": 1}},
    "ironpeaks": {"m": {"tunic": 1, "trousers": 1, "boots": 1, "belt": 1}, "f": {"tunic": 1, "apron_dress": 1, "boots": 1, "belt": 1}, "child": {"tunic": 1}},
    "ashlands": {"m": {"tunic": 1, "riding_trousers": 1, "soft_boots": 1, "belt": 1}, "f": {"tunic": 1, "riding_trousers": 1, "soft_boots": 1, "belt": 1}, "child": {"tunic": 1}},
}
METAL = {"heartland": "steel", "greenwood": "steel", "dales": "iron", "ironpeaks": "steel", "ashlands": "iron"}
OFFER = {"heartland": ["candle", "holy_symbol", "bread", "honey"], "greenwood": ["honey", "berries", "candle"], "dales": ["bread", "ale", "honey"],
         "ironpeaks": ["iron_bar", "ale", "holy_symbol"], "ashlands": ["meat", "dried_meat"]}
items, gear, interactions = [], {}, []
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
# the age's crafts: a smith makes steel and the arms of steel, a tailor the cloth, a chandler the candle
STEEL_ARMS = {"longsword": 3, "warhammer": 2, "halberd": 2, "great_helm": 2, "plate_armour": 6}
interactions.append({"id": "make_steel_bar", "category": "work", "target": "object:forge",
                     "pre": ["knows:smithing", "has:hammer", "has:iron_bar>=2", "has:charcoal>=3"],
                     "eff": ["has:iron_bar-2", "has:charcoal-3", "has:steel_bar+1", "skill:smithing+0.02", "moodlet:made_something"],
                     "duration": 16, "cost": 16, "fsm": "Work", "legal": [], "visibility": "public", "from_target": True, "reserve": True})
for iid, n in STEEL_ARMS.items():
    interactions.append({"id": "make_" + iid, "category": "work", "target": "object:forge",
                         "pre": ["knows:smithing", "knows:craft_fantasy", "has:hammer", "has:steel_bar>=%d" % n, "has:charcoal>=2"],
                         "eff": ["has:steel_bar-%d" % n, "has:charcoal-2", "has:%s+1" % iid, "skill:smithing+0.03", "moodlet:made_something"],
                         "duration": 14 + 4 * n, "cost": 14 + 4 * n, "fsm": "Work", "legal": [], "visibility": "public", "from_target": True, "reserve": True})
for iid, cloth in {"kirtle": 2, "surcoat": 2, "hooded_cloak": 3}.items():
    interactions.append({"id": "make_" + iid, "category": "work", "target": "self",
                         "pre": ["knows:weaving", "has:cloth>=%d" % cloth],
                         "eff": ["has:cloth-%d" % cloth, "has:%s+1" % iid, "skill:weaving+0.02", "moodlet:made_something"],
                         "duration": 10, "cost": 10, "fsm": "Work", "legal": [], "visibility": "private"})
interactions.append({"id": "make_kite_shield", "category": "work", "target": "self",
                     "pre": ["knows:carpentry", "knows:craft_fantasy", "has:plank>=2", "has:leather>=1"],
                     "eff": ["has:plank-2", "has:leather-1", "has:kite_shield+1", "skill:carpentry+0.02", "moodlet:made_something"],
                     "duration": 12, "cost": 12, "fsm": "Work", "legal": [], "visibility": "private"})
interactions.append({"id": "make_candle", "category": "work", "target": "self", "pre": ["has:beeswax>=1"],
                     "eff": ["has:beeswax-1", "has:candle+2", "moodlet:made_something"], "duration": 4, "cost": 4, "fsm": "Work",
                     "legal": [], "visibility": "private"})
interactions.append({"id": "make_holy_symbol", "category": "work", "target": "self", "pre": ["knows:carpentry", "has:log>=1"],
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
put("ai/regional/items.json", {"_merge": True, "items": items})
put("ai/regional/interactions.json", {"_merge": True, "interactions": interactions})
put("ai/regional/knowledge.json", {"_merge": True, "knowledge": [{"id": "craft_fantasy", "requires": [], "learn_ticks": 48, "self_ticks": None}]})
loc("knowledge.craft_fantasy.name", "ремёсла королевств", "crafts of the kingdoms")
loc("skill.craft_fantasy.name", "ремёсла королевств", "crafts of the kingdoms")
reg = base("ai/regional/regions.json")
put("ai/regional/regions.json", {
    "_doc": "LR-288: вещи поясов сеттинга фэнтези (формат content/ai/regional/regions.json): век стали, одежда, ремёсла.",
    "belts": {b: {"metal": METAL[b], "knowledge": ["craft_fantasy"], "clothes": CLOTHES[b], "offerings": OFFER[b], "native": NATIVE[b]} for b in ALL_BELTS},
    "cultures": {c: {"belt": d["belt"]} for c, d in CULTURES.items()},
    "races": {k: v for k, v in reg.get("races", {}).items() if k in KINDS}})
put("ai/gear.json", dict({"_merge": True}, **gear))
put("combat/sim_bridge.json", {"_merge": True,
    "weapon_items": base("combat/sim_bridge.json")["weapon_items"] + ["longsword", "warhammer", "halberd"],
    "weapon_of_item": {"longsword": "sword", "warhammer": "mace", "halberd": "spear"},
    "armor_of_item": {"plate_armour": "bronze_plate", "great_helm": "helmet"},
    "shield_of_item": {"kite_shield": "kite"}})

# --- buildings: the procedural house styles of the age ------------------------------------------------
put("sprites_2d/build3d.json", {"_merge": True, "styles": {
    "feudal": {"wall": "daub", "roof": "thatch", "pitch": 0.55, "eave_m": 0.45, "gable_over_m": 0.35, "wall_m": 2.6, "shapes": ["gable", "gable", "hip"],
               "trim": "#3b2a1c", "door": "#4a3420", "plinth": "#7c776c", "interior": "#c9b894", "shutters": "#5a3e28", "moss": 0.3,
               "chimney": 0.6, "porch": 0.3, "materials": {"log": "plank", "plank": "plank", "daub": "daub", "stone": "stone", "brick": "stone"}},
    "burgher": {"wall": "daub", "roof": "tile", "pitch": 0.75, "eave_m": 0.3, "gable_over_m": 0.25, "wall_m": 3.0, "shapes": ["gable"],
                "trim": "#2c1f16", "door": "#5b2e1e", "plinth": "#8a8478", "interior": "#d6c6a2", "shutters": "#2f5a3a", "moss": 0.15,
                "chimney": 0.8, "porch": 0.2, "materials": {"log": "daub", "plank": "daub", "daub": "daub", "stone": "stone", "brick": "stone"}},
    "timber": {"wall": "log", "roof": "shingle", "pitch": 0.6, "eave_m": 0.5, "gable_over_m": 0.4, "wall_m": 2.5, "shapes": ["gable"],
               "trim": "#2f2418", "door": "#3d2c1a", "plinth": "#6e6a5f", "interior": "#8a6a48", "moss": 0.45, "chimney": 0.4, "porch": 0.6,
               "materials": {"log": "log", "plank": "plank", "daub": "log", "stone": "stone", "brick": "stone"}},
    "elven": {"wall": "plank", "roof": "shingle", "pitch": 0.9, "eave_m": 0.6, "gable_over_m": 0.5, "wall_m": 3.2, "shapes": ["gable", "hip"],
              "trim": "#c9b37a", "door": "#5d6b3a", "plinth": "#9aa08a", "interior": "#e2d8b8", "shutters": "#6f8a4a", "moss": 0.5,
              "chimney": 0.0, "porch": 0.8, "materials": {"log": "plank", "plank": "plank", "daub": "plank", "stone": "stone", "brick": "stone"}},
    "burrow": {"wall": "daub", "roof": "turf", "pitch": 0.25, "eave_m": 0.5, "gable_over_m": 0.3, "wall_m": 2.1, "shapes": ["hip"],
               "trim": "#3f2e1c", "door": "#2f6a3a", "plinth": "#7a7466", "interior": "#d8c49a", "shutters": "#b0472e", "moss": 0.6,
               "chimney": 0.7, "porch": 0.5, "materials": {"log": "daub", "plank": "plank", "daub": "daub", "stone": "stone", "brick": "stone"}},
    "horde": {"wall": "mud", "roof": "flat", "pitch": 0.0, "eave_m": 0.2, "gable_over_m": 0.15, "wall_m": 2.4, "shapes": ["flat"],
              "trim": "#3a2216", "door": "#4b2c1c", "plinth": "#6a5a4a", "interior": "#8a6a4a", "moss": 0.05, "chimney": 0.1, "porch": 0.2,
              "materials": {"log": "plank", "plank": "plank", "daub": "mud", "stone": "stone", "brick": "mud"}}}})
put("sprites_2d/build_mats.json", {"_merge": True, "style_sets": {"feudal": "forest", "burgher": "forest", "timber": "forest", "elven": "forest",
                                                                  "burrow": "forest", "horde": "steppe"}})
put("ui/themes/forest.json", {"_merge": True, "belts": ["heartland", "greenwood", "dales"]})
put("ui/themes/northern.json", {"_merge": True, "belts": ["ironpeaks"]})
put("ui/themes/steppe.json", {"_merge": True, "belts": ["ashlands"]})
for bid, (blurb_ru, blurb_en, mat_ru, mat_en) in {
        "heartland": ("Деревни под замком: пашни, приход, ярмарка и рыцарь, которому должен.", "Villages under the castle: fields, a parish, a fair and a knight you owe.",
                      "фахверк, солома, камень", "timber frame, thatch, stone"),
        "greenwood": ("Заставы на опушке: охота, травы, друиды и эльфы, которые смотрят сверху.", "Lodges at the forest edge: hunting, herbs, druids and elves watching from above.",
                      "брёвна, гонт, мох", "logs, shingles, moss"),
        "dales": ("Норы в холмах и сады: пиво, сыр, соседи и никаких приключений.", "Burrows in the hills and orchards: ale, cheese, neighbours and no adventures.",
                  "глина, дёрн, круглые двери", "clay, turf, round doors"),
        "ironpeaks": ("Чертог под горой: горн, клятва, рудник и родовая книга.", "A hall under the mountain: the forge, the oath, the mine and the book of lineages.",
                      "камень, железо, руны", "stone, iron, runes"),
        "ashlands": ("Стан орды: вожак, костёр, набег и пепел на ветру.", "A camp of the horde: the chief, the fire, the raid and ash on the wind.",
                     "глина, шкуры, кости", "mud, hides, bones")}.items():
    loc("ui2d.nl.belt.%s.blurb" % bid, blurb_ru, blurb_en)
    loc("ui2d.nl.belt.%s.mat" % bid, mat_ru, mat_en)
FOUNDERS = {
    "heartland": [("hedge_knight", "hardy", "proud", "Безземельный рыцарь", "Служил трём лордам и ни одному не остался должен.", "Hedge knight", "Served three lords and owed none of them."),
                  ("guild_master", "handy", "unscrupulous", "Цеховой мастер", "Поднял дом молотком и векселем.", "Guild master", "Raised the house with a hammer and a bill of exchange."),
                  ("acolyte", "pious", "stubborn", "Послушник Зари", "Ушёл из монастыря, но не из веры.", "Acolyte of the Dawn", "Left the cloister but not the faith.")],
    "greenwood": [("ranger", "hardy", "loner", "Следопыт", "Знал лес лучше людей.", "Ranger", "Knew the forest better than people."),
                  ("druid", "curious", "fickle", "Друид", "Говорил с дубами, и дубы отвечали.", "Druid", "Spoke with the oaks, and the oaks answered.")],
    "dales": [("brewer", "sociable", "gluttonous", "Пивовар", "Его эль помнят три долины.", "Brewer", "Three dales remember his ale."),
              ("wanderer", "curious", "frail", "Непоседа", "Единственный в роду, кто ушёл за холмы и вернулся.", "Wanderer", "The only one of the kin who went beyond the hills and came back.")],
    "ironpeaks": [("runecarver", "handy", "stubborn", "Резчик рун", "Ковал клинки, о которых поют.", "Rune carver", "Forged blades they sing of."),
                  ("delver", "hardy", "loner", "Глубинник", "Нашёл жилу, которую искали сто лет.", "Delver", "Found the vein they sought for a hundred years.")],
    "ashlands": [("warchief", "hardy", "proud", "Вожак", "Взял стан силой и удержал его хитростью.", "Warchief", "Took the camp by strength and held it by cunning."),
                 ("shaman", "pious", "loner", "Шаман", "Слышал Красный клык во сне.", "Shaman", "Heard the Red Fang in his sleep.")]}
nl = {"_merge": True, "founders": {}}
for bid, fs in FOUNDERS.items():
    nl["founders"][bid] = [{"id": f[0], "gift": f[1], "curse": f[2]} for f in fs]
    for f in fs:
        loc("ui2d.nl.founder.%s.name" % f[0], f[3], f[5])
        loc("ui2d.nl.founder.%s.desc" % f[0], f[4], f[6])
put("ui/new_lineage.json", nl)
cc = base("ai/character_creation.json")
put("ai/character_creation.json", {"_merge": True, "races": ["human", "halfling", "elf", "half_elf", "dwarf", "gnome", "half_orc", "orc", "goblin"]})

# the drawn people: the new kinds borrow shapes, the cultures borrow the outfits of the old belts
put("sprites_2d/lpc2d.json", {"_merge": True, "peoples": {
    "halfling": {"t": {"sx": 0.96, "sy": 0.9, "body_sy": 0.66}},
    "gnome": {"add": ["ears_medium"], "t": {"sx": 0.94, "sy": 0.88, "body_sy": 0.64}},
    "human": {}}})
OUTFIT = {"crown_village": ("forest_shirt", "north_shirt", "north_mail", "forest_druid"),
          "free_city": ("north_shirt", "forest_shirt", "north_mail", "forest_druid"),
          "outlaw_band": ("forest_hunter", "forest_hunter", "north_hide", "forest_hunter"),
          "warden_lodge": ("forest_hunter", "forest_shirt", "forest_hunter", "forest_druid"),
          "elven_court": ("forest_elven", "forest_leaf", "forest_elven", "forest_leaf"),
          "dale_halflings": ("forest_shirt", "forest_shirt", "forest_hunter", "forest_druid"),
          "mountain_hold": ("north_shirt", "north_fur", "north_mail", "north_shaman"),
          "gnome_warren": ("north_shirt", "north_fur", "north_mail", "north_shaman"),
          "ogre_clan": ("north_hide", "north_hide", "north_hide", "north_shaman"),
          "orc_horde": ("steppe_kaftan", "steppe_fur", "steppe_lamellar", "steppe_kam"),
          "goblin_warren": ("steppe_kaftan", "steppe_kaftan", "steppe_lamellar", "steppe_kam"),
          "wyrm_lair": ("north_hide", "north_hide", "north_hide", "north_hide")}
put("sprites_2d/figures2d.json", {"_merge": True,
    "cultures": {c: {"daily": o[0], "festive": o[1], "war": o[2], "rite": o[3]} for c, o in OUTFIT.items()},
    "cultures_people": {c: d["species"] for c, d in CULTURES.items()}})


# --- write --------------------------------------------------------------------------------------------
def dump(j):
    return json.dumps(j, ensure_ascii=False, indent=1) + "\n"


def main():
    check = "--check" in sys.argv
    out = {OUT / rel: dump(j) for rel, j in FILES.items()}
    for lang, d in (("ru", RU), ("en", EN)):
        out[BASE / "loc" / lang / "setting_fantasy.json"] = dump(dict({"_doc": "LR-288: тексты сеттингов (tools/content_gen/gen_setting_fantasy.py)."}, **dict(sorted(d.items()))))
    out[BASE / "settings" / "mythic" / "setting.json"] = dump({
        "_doc": "LR-288: базовый сеттинг — сама content/ (слой пуст). Сеттинги: content/settings/<id>/setting.json (sim/data_fs.hpp).",
        "name": "setting.mythic.name", "desc": "setting.mythic.desc", "order": 1, "default": True, "tech_level": "bronze"})
    bad = []
    for p, text in out.items():
        if check:
            if not p.exists() or p.read_text(encoding="utf-8") != text:
                bad.append(str(p.relative_to(ROOT)))
            continue
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
    if check:
        for b in bad:
            print("differs:", b)
        sys.exit(1 if bad else 0)
    print("wrote %d files" % len(out))


if __name__ == "__main__":
    main()

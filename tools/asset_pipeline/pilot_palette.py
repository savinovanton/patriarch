PALETTE = {
    "Oak":"66503f", "Cedar":"785d42", "Pine":"75604e", "Cut":"967151",
    "Ridge":"594637", "Pitch":"39291f", "Trim":"8f704f", "Lime":"e0cba1",
    "Verdigris":"344941", "Shake":"564c40", "SlateWood":"474540", "Ochre":"903e28",
    "Mica":"213135", "Door":"69402b", "Brick":"994c36", "Stone":"6a635a",
    "Aspen":"a5a49a", "Silver":"8d938f", "Brass":"c38f41", "Iron":"343332",
    "Rope":"715233", "Canvas":"bfaf89", "Deck":"a08763", "Hull":"74452b",
    "Hay":"ba9351", "Straw":"d8b566", "Stubble":"937448", "Soil":"795139",
    "Rye":"c8a84e", "Shoots":"87934b", "Leaf":"536833", "Sunleaf":"788337",
    "DeepLeaf":"3f542c", "Apple":"ae4625", "Hide":"814128", "Cream":"d5c6a9",
    "Bale":"b99866", "Ground":"6c7064", "Water":"223e42", "Snow":"e2edf2",
}


def angles(name):
    angle = {"church": -42, "barge": 26, "mill": 23, "manor": 29}.get(name, 38)
    return dict(front=(angle, 24), back=(angle+172, 31), map=(angle-13, 55),
                lod0=(angle-13, 55), lod1=(angle-13, 55), snow=(angle-19, 28))

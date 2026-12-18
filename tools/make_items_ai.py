"""Paints the game's item sprites with a local ComfyUI: data/item/<picture>.png, 64 x 64, see-through background.

This replaces the code-drawn sprites of tools/make_items.py with painted ones. The game only reads the PNGs.

Needs: Python 3 with Pillow, and ComfyUI running at http://127.0.0.1:8188 (C:\\CPP\\CustomComfyUI: run_nvidia_gpu.bat or
Start Studio.bat) with an SDXL/Illustrious checkpoint (default NovaCartoonILV6) and the birefnet background-removal model.

Run it with:
  python tools/make_items_ai.py "Bread" "Iron Short Sword"     only these items (base name or material + name)
  python tools/make_items_ai.py --ids 1-22                     items by id range
  python tools/make_items_ai.py --all                          every item in data/itemdb.txt
  Options: --seed N (added to each item's own seed, to try again), --model NAME, --sheet NAME (contact sheet file name),
           --dry (print the prompts only), --preview (cut-outs and sheet only, data/item left alone),
           --tries N (N seeds per item on one sheet to pick from; keep the good one in SEEDS),
           --start (start ComfyUI from --comfy C:\\CPP\\CustomComfyUI if it is not running, and stop it at the end).
Then build the game, which packs data/ into data.pak.

How a sprite is made:
  1. The item's subject (SUBJECTS below, or its name in lower case) goes into one shared style prompt, on a plain
     backdrop colour the item does not have (BACKDROP).
  2. ComfyUI paints it at 1024 x 1024, cuts it out with birefnet and keys out the backdrop left in its gaps
     (StudioColorKey). One picture at a time, so the GPU runs one job.
  3. Here the cut-out is trimmed to its subject, shrunk to fit 60 x 60, and given the same dark outline as
     make_items.py's sprites, so it reads on any slot colour.
The full-size cut-outs go to out/art_preview/items_big/, and a contact sheet of this run's sprites to
out/art_preview/<sheet>.png. Like make_items.py, this overwrites the sprites it is given. It refuses to run while
koboldsurvival.exe is open: it waits for the game to close (and has ComfyUI let go of its models meanwhile), because
both use the GPU.
"""
import argparse
import hashlib
import io
import json
import os
import subprocess
import sys
import time
import urllib.parse
import urllib.request
import uuid

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_items  # noqa: E402  (read_items: names, materials and file names from itemdb.txt)
import item_shapes  # noqa: E402  (drawn starting shapes for items words alone get wrong)

REPO = make_items.REPO
OUT = make_items.OUT
PREVIEW = os.path.join(REPO, 'out', 'art_preview')
BIG = os.path.join(PREVIEW, 'items_big')
SERVER = 'http://127.0.0.1:8188'
MODEL = 'NovaCartoonILV6.safetensors'
SIZE = 64
FIT = 60
OUTLINE = (22, 12, 16)

# "Game icon" or "inventory" in the prompt made the model draw UI cards, name plates and badges, so the style names
# only the look (pixel art, outline, colours) and the negative prompt bans text, UI and emblems.
STYLE = ('masterpiece, best quality, pixel art, {subject}, single object, isolated object, centered, whole object in view, '
         'no humans, object focus, still life, bold dark outline, vibrant saturated colors, high contrast, '
         'simple background, {backdrop} background')
NEGATIVE = ('worst quality, low quality, lowres, blurry, jpeg artifacts, text, english text, letters, words, watermark, '
            'signature, logo, user interface, ui, card, label, caption, name plate, health bar, button, badge, emblem, '
            'crest, plaque, frame, border, multiple views, cropped, out of frame, person, human, hand, holding, '
            'character, scenery, table, floor, ground, cast shadow, gradient background, photo, realistic')
# Meat came out as whole animals or dishes in pans, and bones as living animals
NEG_MEAT = ', living animal, creature, eyes, fur, feathers, frying pan, pot, cauldron, plate, grill, bowl, fire'
NEG_BONES = ', living animal, creature, fur, feathers, skin, flesh'

# What each item shows. Keys are the full item name (material + name). Items not listed use their name in lower case.
SUBJECTS = {
    'Iron Ore': 'rough grey rock chunk with rusty orange iron ore veins',
    'Rotten Log': 'short cut rotten log, grey-brown crumbling bark with holes, patches of green moss on top, two small pale mushrooms on its side, dark soft rotted end grain',
    'Healing Herb': 'bundle of green healing herb leaves with a small pink flower, tied with twine',
    'Gold Coin': 'single shiny gold coin with a star emblem',
    'Wolf Pelt': 'folded grey wolf fur pelt with the wolf head',
    'Ancient Relic': 'ancient carved stone idol relic with a glowing cyan gem',
    'Health Potion': 'round glass potion bottle filled with red liquid, cork stopper',
    'Mana Potion': 'conical glass flask filled with glowing blue liquid, cork stopper',
    'Elixir of Might': 'square glass bottle with glowing orange liquid and gold label, cork stopper',
    'Bread': 'loaf of crusty brown bread with scored top',
    'Antidote': 'glass flask with green liquid and a white label with a red cross, cork stopper',
    'Apple': 'single shiny red apple with a green leaf',
    'Wild Berries': 'small pile of dark purple wild berries with green leaves',
    'Hard Biscuit': 'square hardtack biscuit with holes',
    'Cheese Wedge': 'yellow cheese wedge with holes',
    'Smoked Fish': 'whole smoked fish, golden brown',
    'Honey Cake': 'small layered cake dripping with golden honey',
    'Mutton Pie': 'golden baked meat pie in a tin dish, steam',
    'Stew Bowl': 'wooden bowl of hot brown stew with carrot and potato, steam',
    'Roast Boar Leg': 'big roasted boar leg on the bone, golden brown',
    'Trail Ration': 'small cloth bundle of travel rations tied with string, bread and dried meat',
    'Wood Log': 'short cut pine log with bark, light end grain with rings',
    'Water': 'small wooden bucket full of clear blue water, iron bands',
    'Iron Ingot': 'single grey iron ingot bar',
    'Mushroom': 'single brown forest mushroom',
    'Poison Mushroom': 'single purple toadstool mushroom with white spots',
    'Bones': 'small pile of crossed white bones',
    'Stone': 'single rough grey stone rock',
    'Dragon Crystal': 'glowing purple crystal shard with an orange fiery core',
    'Gizmo': 'small brass clockwork gadget of cogs and a coil spring',
    'Torch': 'wooden torch with cloth wrap and a burning flame, diagonal',
    'Sulfur': 'small heap of bright yellow sulfur crystals and powder',
    'Sulfur Ore': 'chunk of dark grey rock streaked with yellow sulfur veins',
    'Bomb': 'round black iron bomb with a lit fuse and sparks',
    # Head
    'Leather Cap': 'plain soft brown leather skullcap, simple rounded cap, no horns, no face, empty', 'Leather Hood': 'brown leather hood',
    'Iron Coif': 'iron chainmail coif hood', 'Bronze Helm': 'bronze open helmet with nose guard',
    'Steel Visor': 'steel visored helmet', 'Iron Bascinet': 'pointed iron bascinet helmet with mail aventail',
    'Steel Sallet': 'steel sallet helmet with eye slit', 'Iron Great Helm': 'iron great helm, flat top, eye slit and breaths',
    'Silver Circlet': 'thin silver circlet with a blue gem', 'Silver Crown': 'silver crown with gems',
    # Torso
    'Leather Tunic': 'green cloth tunic with a leather belt', 'Leather Jerkin': 'sleeveless brown leather jerkin with laces',
    'Bone Lamellar Vest': 'vest armor of small bone plates laced together',
    'Bronze Brigandine': 'red cloth brigandine vest with bronze rivets',
    'Iron Hauberk': 'iron chainmail shirt with sleeves', 'Bronze Breastplate': 'bronze breastplate armor',
    'Iron Cuirass': 'iron cuirass armor with leather straps', 'Steel Chestplate': 'steel chest plate armor with pauldrons',
    'Steel Full Plate': 'empty steel plate armor torso piece on its own, breastplate with pauldrons and gorget, no helmet, no head, no arms, no legs, no person',
    'Silver Ceremonial Plate': 'ornate silver ceremonial plate armor with gold trim and a blue gem',
    'Leather Cloak': 'red hooded cloak with a gold clasp',
    # Legs
    'Leather Breeches': 'brown leather knee breeches', 'Leather Trousers': 'brown leather trousers',
    'Bone Leggings': 'leg armor of bone plates', 'Bronze Chausses': 'bronze mail chausses leg armor',
    'Bronze Tassets': 'bronze tasset thigh plates hanging from a belt', 'Iron Cuisses': 'iron cuisses thigh armor with knee cops',
    'Iron Greaves': 'pair of iron greaves shin armor', 'Steel Plate Leggings': 'steel plate leg armor',
    'Iron Mail Leggings': 'iron chainmail leggings', 'Silver Gilded Greaves': 'pair of silver greaves with gold trim',
    # Feet
    'Leather Sandals': 'pair of leather sandals', 'Leather Shoes': 'pair of brown leather shoes',
    'Leather Boots': 'pair of brown leather boots', 'Leather Riding Boots': 'tall leather riding boots with spurs',
    'Bronze Hobnail Boots': 'leather boots with bronze hobnail soles', 'Bone Wrappings': 'pale cloth foot wrappings',
    'Iron Marching Boots': 'leather marching boots with iron toe caps', 'Iron Sabatons': 'iron sabatons armored shoes',
    'Steel Sollerets': 'pointed steel sollerets armored shoes', 'Steel Warboots': 'heavy spiked steel war boots',
    # Accessories
    'Bronze Band': 'plain bronze arm band', 'Bone Charm': 'bone tooth charm on a leather cord with red beads',
    'Iron Bracelet': 'iron bracelet', 'Bronze Brooch': 'round bronze brooch with a red gem',
    'Silver Ring': 'silver ring with a blue gem', 'Silver Amulet': 'silver amulet with a green gem on a chain',
    'Silver Pendant': 'silver pendant with a purple crystal on a chain', 'Bone Talisman': 'round bone talisman with red rune on a cord',
    'Steel Torc': 'steel neck torc with round ends',
    # Weapons
    'Iron Short Sword': 'iron short sword, diagonal', 'Steel Long Sword': 'steel long sword, diagonal',
    'Iron Axe': 'iron hand axe with wooden handle, diagonal', 'Bronze Mace': 'bronze flanged mace with wooden handle, diagonal',
    'Iron Flail': 'iron spiked ball flail on a chain with wooden handle', 'Steel Rapier': 'steel rapier with gold swept hilt, diagonal',
    'Bronze Dagger': 'bronze dagger, diagonal', 'Iron Knife': 'iron knife with wooden handle, diagonal',
    'Steel Stiletto': 'thin steel stiletto dagger, diagonal', 'Wood Buckler': 'small round wooden buckler shield with iron boss',
    'Iron Kite Shield': 'red kite shield with iron rim and cross', 'Steel Tower Shield': 'tall rectangular steel tower shield with blue and gold cross',
    'Steel Greatsword': 'large steel two-handed greatsword, diagonal', 'Iron Warhammer': 'iron war hammer with wooden handle, diagonal',
    'Bronze Battleaxe': 'double-bladed bronze battle axe with wooden handle',
    'Short Bow': 'small curved wooden short bow drawn vertically with a single straight bowstring, not a crossbow',
    'Long Bow': 'simple tall wooden longbow drawn vertically, one plain curved D-shaped stave with a single straight bowstring, no stock, no trigger, not a crossbow', 'Crossbow': 'wooden crossbow with iron prod',
    'Wood Arrows': 'bundle of three wooden arrows with red fletching', 'Bone Arrows': 'bundle of three arrows with bone heads and white fletching',
    'Fire Arrows': 'bundle of three burning fire arrows', 'Crossbow Bolts': 'bundle of three short crossbow bolts with red fletching',
}

MEAT = {  # animal: (raw cut, cooked cut)
    'Bear': 'thick bear steak', 'Cow': 't-bone steak', 'Chicken': 'chicken drumstick', 'Boar': 'boar ham hock',
    'Wolf': 'rack of wolf ribs', 'Deer': 'venison loin tied with string', 'Rabbit': 'rabbit leg', 'Fish': 'whole fish',
    'Crab': 'crab claw', 'Lizard': 'lizard tail', 'Snake': 'coiled snake meat', 'Pig': 'two strips of bacon',
    'Sheep': 'lamb chop with bone', 'Duck': 'duck breast', 'Turtle': 'turtle meat in a green shell half',
    'Bat': 'bat wing', 'Frog': 'pair of frog legs', 'Gorlicorn': 'huge purple-tinted meat haunch on the bone',
    'Griffin': 'huge golden-tinted meat haunch on the bone', 'Manticore': 'huge dark red meat haunch on the bone',
}
BONES = {
    'Bear': 'bear skull with fangs and a bone', 'Cow': 'cow skull with horns', 'Chicken': 'chicken wishbone',
    'Boar': 'boar skull with tusks', 'Wolf': 'two crossed wolf bones and a fang', 'Deer': 'deer antlers',
    'Rabbit': 'small rabbit skull with long ear bones', 'Fish': 'fish skeleton', 'Crab': 'empty pale crab claw shell',
    'Lizard': 'lizard skeleton', 'Snake': 'coiled snake skeleton', 'Pig': 'pig skull and a bone', 'Sheep': 'ram skull with curled horns',
    'Duck': 'duck skull with yellow bill', 'Turtle': 'empty bleached turtle shell', 'Bat': 'small bat skeleton with spread wings',
    'Frog': 'frog skeleton', 'Gorlicorn': 'horse-like skull with a purple horn', 'Griffin': 'eagle skull with a golden beak',
    'Manticore': 'lion skull and a curved scorpion stinger bone',
}

# Second pass: subjects the first run drew as something else (badges, cards, animals, crossbows), written out as
# plain shapes the model knows.
SUBJECTS.update({
    'Iron Ore': 'grey rock chunk with rusty brown iron ore veins',
    'Gold Coin': 'single round flat gold coin',
    'Wolf Pelt': 'folded grey fur pelt, animal hide rug',
    'Iron Ingot': 'single grey metal ingot bar, trapezoid brick',
    'Bones': 'small pile of white bones',
    'Hard Biscuit': 'flat square cracker biscuit with holes',
    'Cheese Wedge': 'triangular wedge of yellow cheese with holes',
    'Roast Boar Leg': 'roasted meat leg on the bone, big golden brown drumstick',
    'Trail Ration': 'small cloth bundle tied with string, with bread and dried meat',
    'Leather Cap': 'simple brown leather cap, a rounded hat of stitched leather panels, empty',
    'Leather Hood': 'brown leather hood with a short cape, empty, no face',
    'Iron Coif': 'grey iron chainmail hood, empty, no face',
    'Silver Circlet': 'thin silver tiara headband with a small blue gem',
    'Silver Crown': 'silver royal crown with points and red and blue gems',
    'Leather Tunic': 'green cloth shirt tunic with short sleeves and a leather belt, laid flat',
    'Leather Jerkin': 'brown leather sleeveless vest with a laced front, laid flat',
    'Bone Lamellar Vest': 'sleeveless vest made of rows of small white bone plates, laid flat',
    'Bronze Brigandine': 'red padded sleeveless armor vest covered with bronze rivets, laid flat',
    'Silver Ceremonial Plate': 'ornate silver chest plate armor with gold trim and a blue gem, empty armor',
    'Leather Cloak': 'red hooded cloak with a gold clasp, empty, hanging',
    'Leather Breeches': 'pair of knee length brown leather shorts, laid flat',
    'Bone Leggings': 'pair of pants made of white bone plates, laid flat',
    'Bronze Chausses': 'pair of bronze chainmail pants, laid flat',
    'Bronze Tassets': 'two bronze armor plates hanging from a leather belt',
    'Iron Cuisses': 'pair of iron thigh armor plates with round knee caps, empty armor',
    'Iron Greaves': 'pair of iron shin guards, empty armor',
    'Steel Plate Leggings': 'pair of steel plate armor pants, empty armor, laid flat',
    'Iron Mail Leggings': 'pair of iron chainmail pants, laid flat',
    'Silver Gilded Greaves': 'pair of silver shin guards with gold trim, empty armor',
    'Leather Sandals': 'pair of brown leather sandals with straps',
    'Leather Riding Boots': 'pair of tall brown leather riding boots',
    'Bone Wrappings': 'rolled pale cloth bandage wrappings tied with string',
    'Iron Sabatons': 'pair of iron armored shoes, plate armor boots',
    'Steel Sollerets': 'pair of pointed steel armored shoes, plate armor boots',
    'Steel Warboots': 'pair of heavy steel armored boots with spikes',
    'Bronze Band': 'plain thick bronze ring band',
    'Iron Bracelet': 'plain iron bangle bracelet',
    'Silver Ring': 'silver finger ring with a blue gem',
    'Silver Amulet': 'silver amulet with a green gem hanging on a chain necklace',
    'Steel Torc': 'open steel neck ring, C-shaped twisted metal torc with round ends',
    'Iron Axe': 'iron wood-cutting hand axe with a single blade and a wooden handle, diagonal',
    'Iron Warhammer': 'iron war hammer, square hammer head on a long wooden handle, diagonal',
    'Short Bow': 'wooden recurve bow, archery bow with a string, vertical, no arrow',
    'Long Bow': 'tall wooden archery longbow, a curved stave with a string, vertical, no arrow',
    'Wood Arrows': 'three thin wooden arrows with red feather fletching and pointed steel tips, crossed, long thin sticks',
    'Bone Arrows': 'three thin wooden arrows with white bone tips and white feather fletching, crossed, long thin sticks',
    'Fire Arrows': 'three thin wooden arrows with burning flaming tips, crossed, long thin sticks',
    'Crossbow Bolts': 'three short thick crossbow bolts with red feather fletching and iron tips, crossed',
    'Iron Cuisses': 'two curved iron armor plates for the thighs with round knee guards, metal leg armor pieces',
    'Iron Sabatons': 'pair of iron metal shoes made of overlapping plates, armored footwear only',
    'Steel Sollerets': 'pair of pointed steel metal shoes made of overlapping plates, armored footwear only',
    'Gold Coin': 'single round gold coin, flat disc seen from the front, embossed crown',
})
MEAT.update({'Boar': 'ham hock on the bone', 'Rabbit': 'rabbit leg meat cut', 'Crab': 'single crab claw'})
BONES.update({
    'Chicken': 'single Y-shaped forked wishbone, a small white bird bone', 'Wolf': 'two crossed bones with a wolf fang', 'Deer': 'deer skull with antlers',
    'Fish': 'fish skeleton, head, spine and ribs', 'Snake': 'snake skeleton spine, coiled', 'Duck': 'duck skull with a flat yellow bill',
    'Frog': 'small frog skeleton', 'Boar': 'boar skull with tusks',
})
# A picked try per item: when one comes out wrong, rerun it with --seed 1, 2, ... and keep the good number here, so
# a full rerun gives the same pictures.
SEEDS = {'Leather Breeches': 1, 'Sulfur Ore': 1,
         # the 17 December review (try numbers picked from --tries sheets; 10+ and 20+ are rounds two and three)
         'Bone Lamellar Vest': 1, 'Bronze Brigandine': 2, 'Bronze Breastplate': 1, 'Bone Leggings': 1,
         'Bronze Tassets': 1, 'Iron Cuisses': 1, 'Iron Greaves': 1, 'Silver Gilded Greaves': 2, 'Iron Sabatons': 1,
         'Steel Sollerets': 2, 'Steel Warboots': 1, 'Bone Wrappings': 2, 'Leather Cloak': 1, 'Bronze Helm': 2,
         'Silver Crown': 1, 'Short Bow': 1, 'Steel Greatsword': 1, 'Iron Warhammer': 2, 'Stone': 1, 'Trail Ration': 1,
         'Healing Herb': 1, 'Water': 1, 'Cheese Wedge': 1, 'Bone Talisman': 2, 'Silver Amulet': 1, 'Raw Deer Meat': 1,
         'Raw Duck Meat': 2,
         'Iron Coif': 11, 'Iron Great Helm': 10, 'Bronze Chausses': 11, 'Raw Lizard Meat': 10, 'Cooked Snake Meat': 10,
         'Gizmo': 10,
         'Wood Arrows': 22, 'Bone Arrows': 22, 'Fire Arrows': 22, 'Crossbow Bolts': 21,
         # bones from real anatomy (round four)
         'Bones': 30, 'Turtle Bones': 31, 'Duck Bones': 31, 'Griffin Bones': 32, 'Wolf Bones': 30, 'Bear Bones': 30,
         'Pig Bones': 30, 'Boar Bones': 31, 'Rabbit Bones': 32, 'Deer Bones': 31, 'Sheep Bones': 31, 'Cow Bones': 31,
         'Gorlicorn Bones': 30, 'Manticore Bones': 31, 'Chicken Bones': 32, 'Fish Bones': 32, 'Snake Bones': 31,
         'Lizard Bones': 31, 'Frog Bones': 32, 'Bat Bones': 30, 'Crab Bones': 32}
# Items the model can't draw from words alone (it paints orbs and gems for "cuisses"): these start from the item's
# make_items.py drawing at 1024 px and are repainted by this much (1 = from scratch), keeping the object and framing.
FROM_OLD = {name: 0.75 for name in (
    'Gold Coin', 'Wolf Pelt', 'Wood Log', 'Rotten Log', 'Iron Ingot', 'Bones', 'Wild Berries', 'Hard Biscuit', 'Trail Ration',
    'Leather Cap', 'Steel Visor', 'Steel Sallet', 'Silver Circlet', 'Silver Crown', 'Bone Lamellar Vest', 'Bronze Brigandine',
    'Leather Breeches', 'Leather Trousers', 'Bone Leggings', 'Bronze Chausses', 'Bronze Tassets', 'Iron Cuisses',
    'Iron Greaves', 'Steel Plate Leggings', 'Iron Mail Leggings', 'Silver Gilded Greaves', 'Bone Wrappings',
    'Iron Sabatons', 'Steel Sollerets', 'Steel Warboots', 'Bronze Band', 'Bone Charm', 'Iron Bracelet', 'Silver Ring',
    'Bone Talisman', 'Steel Torc',
    'Iron Flail', 'Short Bow', 'Long Bow', 'Wood Arrows', 'Bone Arrows', 'Fire Arrows', 'Crossbow Bolts',
    'Raw Chicken Meat', 'Raw Deer Meat', 'Raw Rabbit Meat', 'Raw Crab Meat', 'Cooked Crab Meat', 'Raw Lizard Meat',
    'Raw Duck Meat', 'Raw Turtle Meat', 'Cooked Turtle Meat', 'Raw Bat Meat', 'Raw Frog Meat', 'Cooked Frog Meat',
    'Cooked Fish',
    'Chicken Bones', 'Boar Bones', 'Rabbit Bones', 'Crab Bones', 'Turtle Bones', 'Frog Bones')}
GREEN_THINGS = ('Herb', 'Tunic', 'Antidote', 'Amulet', 'Rotten', 'Turtle', 'Lizard', 'Frog', 'Apple')

# Third pass (review of all 166): items that came out as grids, bars, rakes, faces in hoods or the wrong thing start
# from a drawn shape (tools/item_shapes.py: true silhouette, shaded, real material pattern) instead of make_items.py's
# blocky drawing, with these subjects. A shape wins over FROM_OLD.
SUBJECTS.update({
    'Bone Lamellar Vest': 'sleeveless armor vest of small overlapping ivory bone scales laced with brown leather, front view, empty armor, laid flat',
    'Bronze Brigandine': 'sleeveless red cloth armor vest studded with rows of bronze rivets, leather straps with brass buckles, empty, laid flat',
    'Bronze Breastplate': 'polished bronze breastplate, curved metal chest armor with a center ridge, front view, empty armor',
    'Bone Leggings': 'pair of brown leather pants covered in overlapping ivory bone scales, laid flat, empty',
    'Bronze Chausses': 'pair of bronze chainmail pants of fine metal rings with a leather belt, laid flat, empty',
    'Bronze Tassets': 'two bronze armor plate skirts of three overlapping lames hanging from a leather belt, empty armor',
    'Iron Cuisses': 'pair of iron thigh armor plates with round knee cops and leather straps, empty armor pieces',
    'Iron Greaves': 'pair of iron shin guard armor plates with leather straps, empty armor',
    'Silver Gilded Greaves': 'pair of polished silver shin guard armor plates with gold trim edges, empty armor',
    'Iron Sabatons': 'pair of iron plate armor shoes of overlapping metal bands, side view, empty footwear',
    'Steel Sollerets': 'pair of long pointed steel plate armor shoes of overlapping metal bands, side view, empty footwear',
    'Steel Warboots': 'pair of tall heavy steel armored boots with spikes on the shin and toe, side view, empty footwear',
    'Bone Wrappings': 'roll of pale linen bandage wrap, rolled cloth with a loose end, tied with a leather strip',
    'Leather Cloak': 'red cloth cape cloak laid flat with folds, gold round clasp at the collar, no hood, empty, nobody',
    'Leather Hood': 'empty brown leather hood with a short shoulder cape, side view, nobody inside',
    'Iron Coif': 'empty iron chainmail hood with a shoulder cape, side view, nobody inside',
    'Iron Great Helm': 'iron great helm, flat-topped cylindrical knight helmet with a narrow eye slit and breathing holes, empty helmet',
    'Bronze Helm': 'bronze helmet with a brim and a nose guard, side view, empty helmet',
    'Silver Crown': 'silver royal crown with five points tipped with silver balls, red and blue gems on the band',
    'Wood Arrows': 'three wooden arrows with steel arrowheads and red feather fletching, side by side, tied with string, diagonal',
    'Bone Arrows': 'three wooden arrows with white bone arrowheads and white feather fletching, side by side, tied with string, diagonal',
    'Fire Arrows': 'three wooden arrows with burning flaming tips and red fletching, side by side, tied with string, diagonal',
    'Crossbow Bolts': 'three short thick crossbow bolts with iron heads and red fletching, tied with leather, diagonal',
    'Short Bow': 'short wooden recurve bow with a leather grip and a straight bowstring, vertical, no arrow',
    'Long Bow': 'long wooden longbow with a leather grip and a straight bowstring, diagonal, no arrow',
    'Steel Greatsword': 'large steel two-handed greatsword with a wide blade, gold crossguard and leather grip, diagonal',
    'Iron Warhammer': 'iron war hammer with a square hammer head on a long wooden handle, diagonal',
    'Iron Ingot': 'single grey iron ingot, trapezoid metal bar, matte metal',
    'Stone': 'single rough matte grey stone rock, round boulder with cracks, not a crystal, not shiny',
    'Trail Ration': 'small tan cloth sack tied at the top with a leather strip, travel food bag',
    'Healing Herb': 'bundle of fresh green healing herb leaves with a small pink flower, stems tied with twine',
    'Water': 'small wooden bucket with iron bands and a metal handle, full of clear blue water',
    'Cheese Wedge': 'triangular wedge of yellow cheese with holes and an orange rind',
    'Gizmo': 'small brass clockwork gadget of two cogwheels and a coil spring',
    'Bone Talisman': 'round carved bone disc talisman with a red rune, hanging on a leather cord with red beads',
    'Silver Amulet': 'silver chain necklace with an oval silver pendant holding a green gem',
    'Raw Deer Meat': 'raw red venison loin tied with string, a single raw butcher meat cut',
    'Raw Duck Meat': 'raw red duck breast fillet with pale skin on top, a single raw butcher meat cut',
    'Raw Chicken Meat': 'raw pink chicken drumstick with a white bone end, a single raw butcher meat cut',
    'Raw Bat Meat': 'wooden skewer with three small chunks of dark red raw meat',
    'Raw Lizard Meat': 'raw red lizard tail meat, a curved tapering piece with faint scale lines',
    'Cooked Snake Meat': 'roasted golden brown snake meat coiled in a spiral, a single piece of cooked meat',
    'Turtle Bones': 'empty bleached white turtle shell, a dome of hexagon plates, dry bone',
    'Duck Bones': 'bleached white duck skull seen from the side, long flat yellow bill, empty eye socket, dry bone',
    'Griffin Bones': 'bleached white eagle skull seen from the side, hooked golden beak, empty eye socket, dry bone',
    'Wolf Bones': 'two crossed white bones with a wolf fang in the middle, dry bones',
})
# Round two: these went green, kept eyes or heads, or became a clam at 0.7, so they are repainted less (keeping the
# shape's colours) with firmer words and their own negatives.
SUBJECTS.update({
    'Bronze Chausses': 'pair of shiny orange bronze metal chainmail pants made of bronze rings, leather belt, laid flat, empty',
    'Iron Coif': 'empty grey steel chainmail hood with a shoulder cape, silver grey metal rings, side view, nobody inside',
    'Iron Great Helm': 'iron great helm, flat-topped cylindrical knight helmet with a narrow pitch black empty eye slit and breathing holes, empty helmet',
    'Gizmo': 'shiny golden brass clockwork gadget of two polished brass cogwheels and a steel coil spring',
    'Raw Lizard Meat': 'raw red meat cut from a lizard tail, a curved tapering butcher meat piece with a pale cut end, no head',
    'Cooked Snake Meat': 'roasted golden brown meat coiled in a flat spiral like a sausage, cooked meat, no head',
    'Turtle Bones': 'empty bleached ivory turtle carapace, one domed shell of hexagon plates seen from above at an angle, dry bone',
})
EXTRA_NEG = {
    'Bronze Chausses': ', green, cloth, fabric', 'Iron Coif': ', green, blue', 'Iron Great Helm': ', glowing eyes, eyes in the slit',
    'Gizmo': ', rust, rusty, brown', 'Raw Lizard Meat': ', head, eyes, snake, eel, mouth, living animal',
    'Cooked Snake Meat': ', head, eyes, snake head, mouth', 'Turtle Bones': ', clam, oyster, seashell, purple, lid',
}
# How much a drawn shape is repainted: low enough to keep its outline and colours, high enough to paint over it.
SHAPE_DENOISE = 0.7
# Bones (17 December): every bones item was a cartoon (a skull with eyes and a smile, bunny ears on a human skull).
# Each now starts from its real anatomy (item_shapes.py: lateral-view skulls, real skeletons) and names the real
# features, like a natural history specimen. SPECIMEN is added to each; NEG_SPECIMEN bans the cartoon look.
SPECIMEN = ', anatomically accurate natural history museum specimen, bleached dry bone, no flesh'
SUBJECTS.update({k: v + SPECIMEN for k, v in {
    'Bear Bones': 'bear skull, side view, large rounded braincase with a sagittal crest, short broad muzzle, huge canine teeth, lower jaw',
    'Wolf Bones': 'wolf skull, side view, long narrow muzzle, long canine fangs, sagittal crest, lower jaw',
    'Pig Bones': 'domestic pig skull, side view, long straight snout with a flat end, high back of the skull, small tusks, lower jaw',
    'Boar Bones': 'wild boar skull, side view, long wedge-shaped snout, large curved tusks rising from the lower jaw, high crest',
    'Rabbit Bones': 'rabbit skull, side view, long narrow snout with a lattice of small holes on its side, very large round eye socket, long curved front incisors, no ears',
    'Deer Bones': 'deer skull, side view, long slender muzzle, branching antler with several tines growing from the top of the skull',
    'Sheep Bones': 'ram skull, side view, thick spiral horn with ridges curling around beside the skull, long muzzle',
    'Cow Bones': 'cow skull, side view, long straight face, curved horn growing from the top of the skull, lower jaw',
    'Gorlicorn Bones': 'horse skull, side view, very long face, a long gap between front teeth and cheek teeth, a single spiral purple horn on the forehead',
    'Manticore Bones': 'lion skull, side view, short broad muzzle, huge canine fangs, and a curved black scorpion stinger segment beside it',
    'Duck Bones': 'duck skull, side view, round braincase, large eye socket, long flat broad bill',
    'Griffin Bones': 'eagle skull, side view, round braincase, large eye socket under a bony brow, big hooked golden beak',
    'Chicken Bones': 'chicken drumstick bone and a Y-shaped wishbone, leftover bones from a meal',
    'Fish Bones': 'fish skeleton, side view, skull, long spine with thin curved ribs, tail fin rays',
    'Snake Bones': 'snake skeleton, side view, small skull, long S-curved spine of many vertebrae, many thin curved ribs',
    'Lizard Bones': 'lizard skeleton seen from above, pointed skull, spine with short ribs, four splayed legs, long tapering tail',
    'Frog Bones': 'frog skeleton seen from above, wide flat skull with big eye sockets, short spine, long folded hind legs',
    'Bat Bones': 'bat skeleton with spread wings, the wing made of long finger bones with thin dark membrane between them',
    'Turtle Bones': 'empty turtle carapace seen from above, real scute layout, five plates down the middle, four along each side, small plates round the rim',
    'Crab Bones': 'empty crab claw shell, pale chalky exoskeleton, the pincer with a toothed fixed finger and a hinged finger',
    'Bones': 'a femur, a rib and two small bones lying crossed',
}.items()})
NEG_SPECIMEN = ', cartoon, chibi, cute, mascot, smiling, grin, eyes, eyeballs, ears, fur, skin, human skull, halloween'
SHAPE_BONES = [n for n in SUBJECTS if n.endswith('Bones')]
BONES_DENOISE = 0.65

# Ammunition is a family: the arrows share one seed (so the same painting with other heads) and are repainted less.
SEED_AS = {'Bone Arrows': 'Wood Arrows', 'Fire Arrows': 'Wood Arrows'}
SUBJECTS.update({
    'Wood Arrows': 'three long thin wooden arrows fanned out, steel arrowheads, red feather fletching, diagonal',
    'Bone Arrows': 'three long thin wooden arrows fanned out, white bone arrowheads, white feather fletching, diagonal',
    'Fire Arrows': 'three long thin wooden arrows fanned out, burning flaming tips, red feather fletching, diagonal',
    'Crossbow Bolts': 'three short thick crossbow bolts fanned out, broad iron heads, short stubby red vanes, quarrels, diagonal',
})
EXTRA_NEG.update({n: ', bow, crossbow, raft, ladder, fence, rope bundle' for n in
                  ('Wood Arrows', 'Bone Arrows', 'Fire Arrows', 'Crossbow Bolts')})
DENOISE = {'Wood Arrows': 0.6, 'Bone Arrows': 0.6, 'Fire Arrows': 0.6, 'Crossbow Bolts': 0.6,
           'Bronze Chausses': 0.55, 'Iron Coif': 0.55, 'Iron Great Helm': 0.55, 'Gizmo': 0.6, 'Raw Lizard Meat': 0.55,
           'Cooked Snake Meat': 0.6, 'Turtle Bones': 0.6}
# Hoods, helmets and empty armour came back with a face or a little figure inside; skulls with cartoon eyes.
NEG_FACE = ', face, eyes, mouth, head, mannequin, person, character, creature, ghost'
NEG_SKULL = ', cartoon eyes, eyeballs, glowing eyes, smile, grin'
NO_FACE_WORDS = ('Hood', 'Coif', 'Helm', 'Visor', 'Bascinet', 'Sallet', 'Cloak', 'Vest', 'Brigandine', 'Breastplate',
                 'Cuirass', 'Chestplate', 'Plate', 'Hauberk', 'Tunic', 'Jerkin', 'Leggings', 'Chausses', 'Tassets',
                 'Cuisses', 'Greaves', 'Breeches', 'Trousers', 'Boots', 'Sabatons', 'Sollerets', 'Warboots', 'Shoes',
                 'Sandals', 'Wrappings')


def full_name(name, material):
    return (material + ' ' + name) if material else name


def subject(name, material):
    full = full_name(name, material)
    if full in SUBJECTS:
        return SUBJECTS[full]
    if name in SUBJECTS:
        return SUBJECTS[name]
    for word, cooked in (('Raw ', False), ('Cooked ', True)):
        if name.startswith(word):
            animal = 'Fish' if name.endswith(' Fish') else name[len(word):-5]
            cut = MEAT[animal]
            return (('roasted golden brown cooked ' + cut + ', a single piece of cooked meat on its own') if cooked
                    else ('raw red ' + cut + ', a single raw butcher meat cut'))
    if name.endswith(' Bones') and name[:-6] in BONES:
        return 'bleached white ' + BONES[name[:-6]] + ', dry bones'
    return full.lower()


def negative(name):
    if name.startswith('Raw ') or name.startswith('Cooked ') or name == 'Roast Boar Leg':
        return NEGATIVE + NEG_MEAT
    if name.endswith('Bones'):
        return NEGATIVE + NEG_BONES + NEG_SKULL + NEG_SPECIMEN
    if any(w in name for w in NO_FACE_WORDS):
        return NEGATIVE + NEG_FACE
    return NEGATIVE


def backdrop(name, material):
    """A plain, strong colour the item does not have, so the key can find it."""
    full = full_name(name, material)
    if any(w in full for w in GREEN_THINGS):
        return 'blue'
    return 'green'


def seed_for(full, extra):
    return (int(hashlib.sha1(full.encode()).hexdigest()[:8], 16) + extra) % (2 ** 31)


BACKDROP_RGB = {'green': (40, 200, 70), 'blue': (40, 90, 230)}


def init_image(name, material, back):
    """The picture the painting starts from at 1024 x 1024 on the backdrop colour: the item's drawn shape
    (item_shapes.py) if it has one, else make_items.py's drawing."""
    shape = item_shapes.start(full_name(name, material), BACKDROP_RGB[back])
    if shape is not None:
        return shape
    old = make_items.S
    make_items.S = 32  # its 32-unit grid at 32 pixels a unit
    try:
        c = make_items.C()
        make_items.draw_item(c, name, material)
    finally:
        make_items.S = old
    im = Image.new('RGBA', c.im.size, BACKDROP_RGB[back] + (255,))
    im.alpha_composite(c.im)
    return im.convert('RGB')


def upload(im):
    """Sends a picture to ComfyUI's input folder and returns its name there."""
    name = 'kobold_init_' + uuid.uuid4().hex[:8] + '.png'
    buf = io.BytesIO()
    im.save(buf, 'PNG')
    bound = uuid.uuid4().hex
    body = (('--%s\r\nContent-Disposition: form-data; name="image"; filename="%s"\r\nContent-Type: image/png\r\n\r\n'
             % (bound, name)).encode() + buf.getvalue() +
            ('\r\n--%s\r\nContent-Disposition: form-data; name="overwrite"\r\n\r\ntrue\r\n--%s--\r\n' % (bound, bound)).encode())
    req = urllib.request.Request(SERVER + '/upload/image', data=body,
                                 headers={'Content-Type': 'multipart/form-data; boundary=' + bound})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read())['name']


def workflow(prompt, negative, seed, model, prefix, init=None, denoise=1.0):
    if init:  # paint over the old drawing: same object and framing, new look
        latent = {'4': {'class_type': 'VAEEncode', 'inputs': {'pixels': ['13', 0], 'vae': ['1', 2]}},
                  '13': {'class_type': 'LoadImage', 'inputs': {'image': init}}}
    else:
        latent = {'4': {'class_type': 'EmptyLatentImage', 'inputs': {'width': 1024, 'height': 1024, 'batch_size': 1}}}
        denoise = 1.0
    return {
        **latent,
        '1': {'class_type': 'CheckpointLoaderSimple', 'inputs': {'ckpt_name': model}},
        '2': {'class_type': 'CLIPTextEncode', 'inputs': {'text': prompt, 'clip': ['1', 1]}},
        '3': {'class_type': 'CLIPTextEncode', 'inputs': {'text': negative, 'clip': ['1', 1]}},
        '5': {'class_type': 'KSampler', 'inputs': {'model': ['1', 0], 'positive': ['2', 0], 'negative': ['3', 0],
              'latent_image': ['4', 0], 'seed': seed, 'steps': 28, 'cfg': 6.0, 'sampler_name': 'euler_ancestral',
              'scheduler': 'normal', 'denoise': denoise}},
        '6': {'class_type': 'VAEDecode', 'inputs': {'samples': ['5', 0], 'vae': ['1', 2]}},
        '7': {'class_type': 'LoadBackgroundRemovalModel', 'inputs': {'bg_removal_name': 'birefnet.safetensors'}},
        '8': {'class_type': 'RemoveBackground', 'inputs': {'bg_removal_model': ['7', 0], 'image': ['6', 0]}},
        '9': {'class_type': 'StudioColorKey', 'inputs': {'image': ['6', 0], 'mask': ['8', 0]}},
        '10': {'class_type': 'MaskToImage', 'inputs': {'mask': ['9', 1]}},
        '11': {'class_type': 'SaveImage', 'inputs': {'images': ['9', 0], 'filename_prefix': prefix + '_rgb'}},
        '12': {'class_type': 'SaveImage', 'inputs': {'images': ['10', 0], 'filename_prefix': prefix + '_mask'}},
    }


def http(path, data=None):
    req = urllib.request.Request(SERVER + path, data=json.dumps(data).encode() if data is not None else None,
                                 headers={'Content-Type': 'application/json'} if data is not None else {})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def run(prompt, negative, seed, model, init=None, denoise=1.0):
    """Queues one picture, waits for it and returns (rgb, mask) as PIL images."""
    prefix = 'kobold_item_' + uuid.uuid4().hex[:8]
    wf = workflow(prompt, negative, seed, model, prefix, init, denoise)
    pid = json.loads(http('/prompt', {'prompt': wf, 'client_id': 'make_items_ai'}))['prompt_id']
    t0 = time.time()
    while True:
        hist = json.loads(http('/history/' + pid))
        if pid in hist:
            entry = hist[pid]
            status = entry.get('status', {})
            if status.get('status_str') == 'error':
                raise SystemExit('ComfyUI failed: ' + json.dumps(status.get('messages', []))[:2000])
            if status.get('completed') or entry.get('outputs'):
                break
        if time.time() - t0 > 600:
            raise SystemExit('ComfyUI took over 10 minutes on one picture')
        time.sleep(0.5)
    imgs = {}
    for node, out in entry['outputs'].items():
        for im in out.get('images', []):
            q = urllib.parse.urlencode({'filename': im['filename'], 'subfolder': im['subfolder'], 'type': im['type']})
            imgs[node] = Image.open(io.BytesIO(http('/view?' + q))).copy()
    return imgs['11'].convert('RGB'), imgs['12'].convert('L')


def to_sprite(rgb, mask):
    """Cut-out at full size, and the 64 x 64 sprite with a dark outline."""
    big = rgb.copy()
    big.putalpha(mask)
    # Drop faint specks: only alpha above a floor counts toward the subject's box
    solid = mask.point(lambda v: 255 if v > 40 else 0)
    box = solid.getbbox()
    if not box:
        raise SystemExit('the cut-out is empty')
    crop = big.crop(box)
    w, h = crop.size
    k = FIT / max(w, h)
    nw, nh = max(1, round(w * k)), max(1, round(h * k))
    # Shrink in two steps (to 4x, then to size) so thin parts keep their weight
    crop = crop.resize((nw * 4, nh * 4), Image.LANCZOS).resize((nw, nh), Image.LANCZOS)
    art = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
    art.alpha_composite(crop, ((SIZE - nw) // 2, (SIZE - nh) // 2))
    a = art.getchannel('A').point(lambda v: 0 if v < 24 else v)
    art.putalpha(a)
    grown = a.point(lambda v: 255 if v > 90 else 0).filter(ImageFilter.MaxFilter(3))
    out = Image.new('RGBA', (SIZE, SIZE), OUTLINE + (0,))
    out.putalpha(grown)
    out.alpha_composite(art)
    return big, out


def game_running():
    try:
        r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq koboldsurvival.exe', '/NH'], capture_output=True, text=True)
        return 'koboldsurvival.exe' in r.stdout.lower()
    except OSError:
        return False


def server_up():
    try:
        http('/system_stats')
        return True
    except OSError:
        return False


def wait_for_no_game():
    """While the game is open, ComfyUI lets go of its models and this waits, so the two never share the GPU."""
    if not game_running():
        return
    print('koboldsurvival.exe is open: waiting for it to close', flush=True)
    if server_up():
        http('/free', {'unload_models': True, 'free_memory': True})
    while game_running():
        time.sleep(10)
    print('game closed, going on', flush=True)


def start_server(folder):
    """Starts ComfyUI from its portable folder and waits until it answers. Returns the process."""
    py = os.path.join(folder, 'python_embeded', 'python.exe')
    log = open(os.path.join(PREVIEW, 'comfyui.log'), 'w', encoding='utf-8', errors='replace')
    proc = subprocess.Popen([py, '-s', os.path.join('ComfyUI', 'main.py'), '--windows-standalone-build',
                             '--disable-auto-launch', '--listen', '127.0.0.1', '--port', '8188'], cwd=folder, stdout=log, stderr=subprocess.STDOUT)
    t0 = time.time()
    while not server_up():
        if proc.poll() is not None:
            raise SystemExit('ComfyUI stopped while starting; see out/art_preview/comfyui.log')
        if time.time() - t0 > 300:
            proc.terminate()
            raise SystemExit('ComfyUI did not answer within 5 minutes')
        time.sleep(2)
    return proc


def contact_sheet(rows, path):
    """rows: (id, label, sprite). Each cell shows the sprite at 2x on a slot-like square, then 1x, then its name."""
    cols = 8
    cw, ch = 176, 168
    n = len(rows)
    sheet = Image.new('RGB', (cols * cw, ((n + cols - 1) // cols) * ch), (41, 18, 22))
    dr = ImageDraw.Draw(sheet)
    for i, (n_id, label, spr) in enumerate(rows):
        x, y = (i % cols) * cw, (i // cols) * ch
        dr.rectangle([x + 6, y + 6, x + 6 + 135, y + 6 + 135], fill=(70, 52, 46), outline=(120, 96, 80))
        big = spr.resize((128, 128), Image.NEAREST)
        sheet.paste(big, (x + 10, y + 10), big)
        dr.rectangle([x + 146, y + 6, x + 146 + 24, y + 6 + 135], fill=(28, 22, 26))
        small = spr.resize((32, 32), Image.LANCZOS)
        sheet.paste(small, (x + 142, y + 30), small)
        dr.text((x + 8, y + 146), (str(n_id) + ' ' + label)[:26], fill=(255, 255, 255))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    sheet.save(path)


def parse_ids(text):
    out = set()
    for part in text.split(','):
        if '-' in part:
            a, b = part.split('-')
            out.update(range(int(a), int(b) + 1))
        elif part:
            out.add(int(part))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('names', nargs='*', help='item names (Bread) or material + name (Iron Short Sword)')
    ap.add_argument('--ids', default='', help='ids or ranges, e.g. 1-22,89')
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--seed', type=int, default=0)
    ap.add_argument('--model', default=MODEL)
    ap.add_argument('--sheet', default='items_ai')
    ap.add_argument('--dry', action='store_true')
    ap.add_argument('--preview', action='store_true', help='write only the cut-outs and the sheet, not data/item')
    ap.add_argument('--tries', type=int, default=1, help='paint each item this many times (seeds --seed, +1, ...) on a '
                    'sheet to pick from, without writing data/item; keep the good number in SEEDS')
    ap.add_argument('--from-old', type=float, default=0, metavar='DENOISE',
                    help='start every chosen item from its make_items.py drawing, repainted this much (0.5 to 0.8)')
    ap.add_argument('--start', action='store_true', help='start ComfyUI if it is not running, and stop it at the end')
    ap.add_argument('--comfy', default=r'C:\CPP\CustomComfyUI', help='the portable ComfyUI folder --start runs')
    ap.add_argument('--keep', action='append', default=[], metavar='"NAME=N"',
                    help='make the sprite from try N of a --tries run (items_big/<picture>_tryN.png) without painting '
                         'again; then put N in SEEDS so a full rerun paints the same')
    args = ap.parse_args()
    if args.keep:
        keep_tries(args.keep)
        return
    ids = parse_ids(args.ids)
    chosen = [it for it in make_items.read_items()
              if args.all or it[0] in ids or it[1] in args.names or full_name(it[1], it[2]) in args.names]
    # A recoloured item (make_items.RECOLOURED: the Mega Bomb is the Bomb in yellow) is not painted: it is made again from its
    # source's sprite once that is painted, or now if only it was chosen
    items = [it for it in chosen if it[1] not in make_items.RECOLOURED]
    recoloured = {it[1] for it in chosen if it[1] in make_items.RECOLOURED}
    if not items and recoloured and not args.dry:
        make_items.write_recoloured(make_items.read_items(), recoloured)
        return
    if not items:
        raise SystemExit('no items chosen: give names, --ids or --all')
    if args.dry:
        for n, name, material, picture in items:
            print(n, picture, '|', subject(name, material), '|', backdrop(name, material))
        return
    os.makedirs(BIG, exist_ok=True)
    wait_for_no_game()
    proc = None
    if not server_up():
        if not args.start:
            raise SystemExit('ComfyUI is not running at ' + SERVER + ' (or pass --start)')
        proc = start_server(args.comfy)
    try:
        rows = make_all(items, args)
    finally:
        if proc:
            proc.terminate()
    if not args.preview and args.tries <= 1:
        rows += make_items.write_recoloured(make_items.read_items(), {it[1] for it in items} | recoloured)
    sheet = os.path.join(PREVIEW, args.sheet + '.png')
    contact_sheet(rows, sheet)
    print('sheet', sheet)


def keep_tries(keeps):
    by_name = {full_name(name, material): (n, picture) for n, name, material, picture in make_items.read_items()}
    rows = []
    for k in keeps:
        full, _, num = k.rpartition('=')
        if full not in by_name:
            raise SystemExit('no item named ' + full)
        n, picture = by_name[full]
        src = os.path.join(BIG, picture[:-4] + '_try%d.png' % int(num))
        cut = Image.open(src).convert('RGBA')
        big, spr = to_sprite(cut.convert('RGB'), cut.getchannel('A'))
        big.save(os.path.join(BIG, picture))
        spr.save(os.path.join(OUT, picture))
        rows.append((n, full, spr))
        print('kept try %s of %s' % (num, picture), flush=True)
    contact_sheet(rows, os.path.join(PREVIEW, 'items_kept.png'))


def make_all(items, args):
    rows = []
    for n, name, material, picture in items:
        wait_for_no_game()
        full = full_name(name, material)
        back = backdrop(name, material)
        prompt = STYLE.format(subject=subject(name, material), backdrop=back)
        denoise = args.from_old or DENOISE.get(full) or (BONES_DENOISE if full in SHAPE_BONES else None) \
            or (SHAPE_DENOISE if full in item_shapes.SHAPES else None) \
            or FROM_OLD.get(full) or FROM_OLD.get(name)
        neg = negative(name) + EXTRA_NEG.get(full, '')
        init = upload(init_image(name, material, back)) if denoise else None
        if args.tries > 1:  # several tries side by side to pick from; data/item is left alone
            for t in range(args.tries):
                wait_for_no_game()
                extra = args.seed + t
                rgb, mask = run(prompt, neg, seed_for(SEED_AS.get(full, full), extra), args.model, init, denoise or 1.0)
                big, spr = to_sprite(rgb, mask)
                big.save(os.path.join(BIG, picture[:-4] + '_try%d.png' % extra))
                rows.append((n, '%s #%d' % (full, extra), spr))
                print('try %d of %s' % (extra, picture), flush=True)
            continue
        t0 = time.time()
        rgb, mask = run(prompt, neg, seed_for(SEED_AS.get(full, full), args.seed + SEEDS.get(full, 0)), args.model, init, denoise or 1.0)
        big, spr = to_sprite(rgb, mask)
        big.save(os.path.join(BIG, picture))
        if not args.preview:
            spr.save(os.path.join(OUT, picture))
        rows.append((n, full, spr))
        print('wrote %s (%.1f s)' % (picture, time.time() - t0), flush=True)
    return rows


if __name__ == '__main__':
    main()

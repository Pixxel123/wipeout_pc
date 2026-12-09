"""TEST ONLY: add the engine light data change to a COPY of a build's scripts/menu_patches.py.
Usage: python3 -I apply-eltest.py <copy>/scripts/menu_patches.py
The four strong-light ship data files (Radius 2.0) in data01.psarc are read as Radius 1.0."""
import sys
p = sys.argv[1]
s = open(p).read()
A = "def main():\n"
B = "    patches = eliminator_patches(a.game, a.limit)\n"
assert s.count(A) == 1 and s.count(B) == 1 and "engine_light_test" not in s
F = '''def engine_light_test(game):
    archive = next((p for p in Path(game).iterdir() if p.name.lower() == 'data01.psarc'), None)
    patches, seen = [], set()
    for ship in ('egx', 'egx_c1', 'egx_n1', 'piranha', 'piranha_c1', 'piranha_n1', 'ag_systems_c1', 'ag_systems_n1'):
        found = archive and stored_entry(archive, f'Data/art/published/hdships/{ship}/EngineLightData.xml')
        if not found:
            print(f'EL TEST: {ship} not found or compressed', flush=True)
            continue
        offset, data = found
        at = data.find(b'<Radius>2.0f</Radius>')
        if at < 0 or offset in seen:
            continue
        seen.add(offset)
        patches.append((f'/app0/{archive.name}', offset + at, b'<Radius>2.0f', b'<Radius>1.0f'))
    print(f'EL TEST: {len(patches)} engine light data changes', flush=True)
    return patches


'''
s = s.replace(A, F + A).replace(B, B + "    patches += engine_light_test(a.game)\n")
open(p, 'w').write(s)
print("applied")

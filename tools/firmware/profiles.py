"""Pinned firmware base adapters."""
RELEASED_BASE = 'kennel30-plugins'
BASES = {
    # hundekraft 3.x: the kennel core (ext/kennel, its own repo) with op1r's patcher at 6b77bf3. Compiled-in
    # plugins link to 'plugin_region'; "loadable" ones ship as content/<name>.knl. Maiko #249 is never patched in
    # (its hooks collide with kennel's, e.g. 0x019B2690): the utilities bundle ships kennel's rebuild instead, the
    # scale / naming / file / undo plugin files. Every plugin file is a choice per build (runtime.file_choices).
    # 'devupd' pokes the SysEx update's two hooks into the base (op1r_plugins.add_devupd_hooks) and sets "devupd"
    # in release.json.
    'kennel30-plugins': {
        'version': '30', 'commit': '6b77bf3fe2a0a006dc79750b34c03c9ba8d8fe01',
        'directory': 'ext/op1r30', 'experimental': True, 'sqlite_cache_cap': True,
        'plugins': True, 'source': 'ext/kennel', 'source_commit': '143f03330d15f3f97431204a51b2a03dd8c372b7',
        'plugin_region': 0x01F08000, 'devupd': True, 'kennel': True,
    },
}

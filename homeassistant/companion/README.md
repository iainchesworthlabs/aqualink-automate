# AquaLink Automate — Home Assistant companion package

Home Assistant content for systems that use Aqualink Automate with MQTT and Home Assistant
discovery. Discovery is on if you use `--mqtt --home-assistant`, or the Home Assistant add-on
with `home_assistant_discovery: true` (default).

For the full installation guide, see **docs/homeassistant-companion.md** in this repository,
or <https://iainchesworthlabs.github.io/aqualink-automate/homeassistant-companion/>.

## Contents

| Folder | Contents | Installation |
|---|---|---|
| `blueprints/automation/aqualink-automate/` | Automation blueprints: low salt (with the quantity of salt to add), equipment problems, app offline, pump runtime too short, chlorinator recovery, ready to swim, frost, spa ready, and automatic stop of an activity scene | Use the import buttons on the docs page, or copy the files to `<config>/blueprints/automation/aqualink-automate/` |
| `blueprints/script/aqualink-automate/` | The "Activity scene" script blueprint. It starts and stops a set of switches (swim, spa, jet pool, …). A timer, and lights only when it is dark, are optional | Import it from the docs page, or copy it to `<config>/blueprints/script/aqualink-automate/` |
| `packages/aqualink_automate.yaml` | The helpers that the blueprints and dashboards use: quiet hours, pool volume, target salt, and template sensors for salt to add, temperature difference, and spa readiness. It also has examples of runtime sensors in comments | Copy it to `<config>/packages/`. First enable [packages](https://www.home-assistant.io/docs/configuration/packages/) |
| `dashboards/aqualink-pool.yaml` | A pool dashboard that uses only standard cards (sections and tiles) | Paste it into the raw configuration editor of a new dashboard |
| `dashboards/aqualink-pool-showcase.yaml` | An alternative dashboard that uses custom cards from HACS | First install the cards that the file header lists. Then paste it into a new dashboard |
| `entity-manifest.json` | The list of the entity ids that the app supplies. CI compares all the YAML files with this list | (not installed) |
| `test-harness/` | The files that CI uses to test this content in a Home Assistant container | (not installed) |

## Design rules for contributors

- **Static entities.** The ids `*.aqualink_automate_<slug>` in `entity-manifest.json` are the
  **same on all systems**. You can use them directly in YAML.
- **Entities from panel labels** (pumps, aux circuits, chlorinators, heaters) are **different
  on each system**. Use them only in examples in comments, or as blueprint inputs without a
  default. This also applies to names that look static, such as the heater label "Solar Heat".
  CI (`scripts/check-ha-companion-entities.ps1`) compares each active
  `*.aqualink_automate_*` reference with the manifest.
- **Helpers of this package** use the prefix `aqualink_`, and never `aqualink_automate_`. Their
  ids are thus always different from the ids of the app.
- **Use only standard cards and integrations.** The only exception is the showcase dashboard,
  which needs HACS. Its label must say this, and it does not replace the standard dashboard.
- **Each alert blueprint must have** quiet hours, a minimum time between messages, a check for
  unavailable entities, and a message that tells the user what to do.

Each release includes this folder as
`aqualink-automate-homeassistant-companion-<version>.zip`. The package adds a `VERSION` file,
and does not include `test-harness/`.

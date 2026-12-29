/**
 * UI Constants — single source of truth for cross-component UI configuration.
 *
 * Loaded as a classic (non-module) script so the values are exposed on the
 * global `window.AquaUI` namespace, matching the existing component/view/store
 * scripts (all plain global functions invoked by Alpine's `x-data`).
 *
 * Load order: this file MUST be referenced from index.html BEFORE the
 * component and view scripts (e.g. immediately after the store scripts and
 * before the `<!-- Component scripts -->` block). Consumers access the
 * namespace lazily (inside getters/methods that Alpine calls after all scripts
 * have loaded), and each consumer keeps an inline fallback so the UI still
 * renders correctly even if this script is absent.
 *
 * Consumed by:
 *   - chemistry-gauge.js / settings-view.js  (chemistry band defaults + key)
 *   - equipment-button.js / pool-graphic.js  (isActiveStatus + device keywords)
 */
(function (global) {
    'use strict';

    // ---- Chemistry bands -----------------------------------------------------
    // localStorage key holding per-gauge band overrides.
    const CHEMISTRY_BANDS_KEY = 'chemistryBands';

    // Three-tier band defaults (Good / Okay / Bad) for each chemistry gauge.
    // Shared between the gauge component (rendering) and the settings view
    // (editing + reset-to-defaults). Display-only fields (min/max/unit/etc.)
    // live in the gauge component; only the editable band fields are here.
    const CHEMISTRY_BAND_DEFAULTS = {
        ph: {
            goodMin: 7.4, goodMax: 7.6,
            okayMin: 7.2, okayMax: 7.8,
            badMin:  7.0, badMax:  8.0
        },
        orp: {
            goodMin: 700, goodMax: 750,
            okayMin: 650, okayMax: 700,
            badMin:  650, badMax:  800
        },
        salt: {
            goodMin: 3500, goodMax: 4000,
            okayMin: 2700, okayMax: 3500,
            badMin:  2700, badMax:  4500
        }
    };

    // ---- Active-status predicate --------------------------------------------
    // Status strings the backend reports (magic_enum names) that mean the
    // device is currently "on/active": On, Running, Heating, Enabled.
    const ACTIVE_STATUS_VALUES = ['on', 'running', 'heating', 'enabled'];

    function isActiveStatus(status) {
        const s = String(status == null ? '' : status).toLowerCase();
        return ACTIVE_STATUS_VALUES.includes(s);
    }

    // ---- Device-classification keyword lists --------------------------------
    // Label substrings (lower-case) used to classify a button/device when no
    // explicit device_type trait is available. Order within a list does not
    // matter; the first matching CLASSIFIER (in icon resolution) wins.
    const DEVICE_KEYWORDS = {
        chlorinator: ['chlor', 'aquapure', 'salt'],
        spa:         ['spa'],
        pump:        ['pump', 'filter'],
        heater:      ['heat']
    };

    function labelMatchesKeywords(label, keywords) {
        const l = String(label == null ? '' : label).toLowerCase();
        return keywords.some((kw) => l.includes(kw));
    }

    // ---- Chlorinator (SWG) health display keys --------------------------------
    // Catalog key for a backend ChlorinatorHealth enum name (see docs/i18n.md),
    // or null for an unknown value (callers fall back to the raw name).
    // Shared by the pool store's health label and the alerts store's
    // chlorinator alert details.
    const SWG_HEALTH_KEYS = {
        'Ok': 'swg_health.ok',
        'TurningOff': 'swg_health.turning_off',
        'Warning_NoFlow': 'swg_health.no_flow',
        'Warning_LowSalt': 'swg_health.low_salt',
        'Warning_HighSalt': 'swg_health.high_salt',
        'Warning_HighCurrent': 'swg_health.high_current',
        'Warning_CleanCell': 'swg_health.clean_cell',
        'Warning_LowVoltage': 'swg_health.low_voltage',
        'Warning_LowTemperature': 'swg_health.low_temperature',
        'Error_CheckPCB': 'swg_health.check_pcb',
        'GeneralFault': 'swg_health.general_fault',
        'Unknown': 'common.unknown'
    };

    function swgHealthKey(health) {
        return SWG_HEALTH_KEYS[String(health)] || null;
    }

    // ---- Chlorinator (SWG) output-state display keys ---------------------------
    // Catalog key for a backend ChlorinatorGeneratingReason enum name — WHY the
    // cell is at its current output. The instantaneous output is 0% whenever the
    // cell is idle, which on its own reads as "off or broken"; the reason is what
    // distinguishes a chlorinator that has been turned off from one that is
    // configured and healthy but waiting for the filter pump. Null for an unknown
    // value (callers fall back to showing nothing).
    const SWG_REASON_KEYS = {
        'Generating': 'swg_reason.generating',
        'Off': 'swg_reason.off',
        'PumpOff': 'swg_reason.pump_off',
        'NoFlow': 'swg_reason.no_flow',
        'Fault': 'swg_reason.fault',
        'Idle': 'swg_reason.idle',
        'Unknown': 'swg_reason.unknown'
    };

    function swgReasonKey(reason) {
        return SWG_REASON_KEYS[String(reason)] || null;
    }

    // ---- Heater fault display text --------------------------------------------
    // Catalogue key for each backend HeaterFaults enum name.
    const HEATER_FAULT_KEYS = {
        'PressureSwitch': 'heater_fault.pressure_switch',
        'HighLimit': 'heater_fault.high_limit',
        'ExternalSwitch1': 'heater_fault.external_switch_1',
        'ExternalSwitch2': 'heater_fault.external_switch_2',
        'AirFlowSwitch': 'heater_fault.air_flow_switch',
        'GasSwitch': 'heater_fault.gas_switch',
        'FieldInterlock': 'heater_fault.field_interlock',
        'TemperatureSensor': 'heater_fault.temperature_sensor',
        'WaterSensorShorted': 'heater_fault.water_sensor_shorted',
        'WaterSensorOpen': 'heater_fault.water_sensor_open',
        'WaterTooHot': 'heater_fault.water_too_hot',
        'AirSensorShorted': 'heater_fault.air_sensor_shorted',
        'CoilSensorShorted': 'heater_fault.coil_sensor_shorted',
        'CoilSensorOpen': 'heater_fault.coil_sensor_open',
        'LowRefrigerantPressure': 'heater_fault.low_refrigerant_pressure',
        'HighRefrigerantPressure': 'heater_fault.high_refrigerant_pressure',
        'Offline': 'heater_fault.offline',
        'Unknown': 'common.unknown'
    };

    // The faults a heater reports, as one line of text; a fault with no catalogue
    // entry shows its raw name.
    function heaterFaultsLabel(faults) {
        if (!faults.length) return window.AquaI18n.t('common.none');
        return faults.map((f) => (HEATER_FAULT_KEYS[f] ? window.AquaI18n.t(HEATER_FAULT_KEYS[f]) : f)).join(', ');
    }

    // ---- Chemistry controller display text ------------------------------------
    // Catalogue keys for the backend ChemicalFeeders and PhChemicals enum names. MBV, a type of
    // feeder, has the same name in all languages.
    const CHEMISTRY_VALUE_KEYS = {
        'None': 'common.none',
        'Granular': 'chemctl.granular',
        'Liquid': 'chemctl.liquid',
        'ErosionHighPressure': 'chemctl.erosion_high_pressure',
        'ErosionLowPressure': 'chemctl.erosion_low_pressure',
        'Salt': 'chem.salt',
        'Unknown': 'common.unknown',
        'Acid': 'chemctl.acid',
        'Base': 'chemctl.base'
    };

    // The rows of the settings of a chemistry controller, as { key, value, cached }. A part that the
    // controller did not send has no rows. A cached row is from before a restart of the app.
    function chemistryControllerRows(controller) {
        const i18n = window.AquaI18n;
        const name = (value) => (CHEMISTRY_VALUE_KEYS[value] ? i18n.t(CHEMISTRY_VALUE_KEYS[value]) : value);
        const date = (value) => (value ? i18n.formatMonthAndDay(...value.split('-').map(Number)) : '--');
        const phValue = (value) => i18n.formatNumber(value, { minimumFractionDigits: 1 });
        const rows = [];
        const add = (cached, ...items) => rows.push(...items.map((item) => ({ ...item, cached: !!cached })));
        if (controller?.orp) {
            const orp = controller.orp;
            add(orp.cached,
                { key: 'chemctl.orp_target', value: `${i18n.formatNumber(orp.setpoint_mv)} mV` },
                { key: 'chemctl.orp_alerts', value: `${i18n.formatNumber(orp.low_alert_mv)} – ${i18n.formatNumber(orp.high_alert_mv)} mV` },
                { key: 'chemctl.orp_feeder', value: name(orp.feeder) },
                { key: 'chemctl.orp_cleaning', value: date(orp.next_cleaning) });
        }
        if (controller?.ph) {
            const ph = controller.ph;
            add(ph.cached,
                { key: 'chemctl.ph_target', value: phValue(ph.setpoint) },
                { key: 'chemctl.ph_alerts', value: `${phValue(ph.low_alert)} – ${phValue(ph.high_alert)}` },
                { key: 'chemctl.ph_feeder', value: `${name(ph.feeder)}, ${name(ph.chemical)}` },
                { key: 'chemctl.ph_cleaning', value: date(ph.next_cleaning) },
                { key: 'chemctl.ph_calibration', value: date(ph.next_calibration) });
        }
        return rows;
    }

    // ---- Light pattern display text -------------------------------------------
    // Catalogue key for each backend LightPatterns enum name.
    const LIGHT_PATTERN_KEYS = {
        'NoPulse': 'light_pattern.no_pulse',
        'TimedSlow': 'light_pattern.timed_slow',
        'TimedMedium': 'light_pattern.timed_medium',
        'TimedFast': 'light_pattern.timed_fast',
        'RandomGroup': 'light_pattern.random_group',
        'RandomSingle': 'light_pattern.random_single',
        'PatternSlow': 'light_pattern.pattern_slow',
        'PatternFast': 'light_pattern.pattern_fast'
    };

    // True if the device is a light that is on at a level the app knows.
    function hasLightLevel(button) {
        return button.brightness_percent != null && isActiveStatus(button.status);
    }

    // A laminar pattern in the language of the page. The colours of a light are text of the panel.
    function lightPatternLabel(name) {
        return LIGHT_PATTERN_KEYS[name] ? window.AquaI18n.t(LIGHT_PATTERN_KEYS[name]) : name;
    }

    // The state of a device as text: the pattern of a light that has one, or else its status, with
    // the level of a light that is on.
    function deviceStateLabel(button) {
        if (LIGHT_PATTERN_KEYS[button.light_pattern]) { return lightPatternLabel(button.light_pattern); }
        const status = buttonStatusLabel(button.status);
        return hasLightLevel(button) ? status + ' \u00b7 ' + window.AquaI18n.formatNumber(button.brightness_percent) + '%' : status;
    }

    // ---- Device operating-state display keys ----------------------------------
    // Catalog key for a backend OperatingStates enum name (magic_enum::enum_name
    // over IAQDevice/OneTouchDevice's OperatingStates — a cross-boundary contract,
    // see diagnostics-view.js's operatingStateClass), or null for an unknown value
    // (callers fall back to the raw name). Shared by the diagnostics device cards
    // and the dashboard/detail equipment status badges.
    const OPERATING_STATE_KEYS = {
        'ColdStart': 'devcard.op_state_coldstart',
        'StartUp': 'devcard.op_state_startup',
        'Scraping': 'devcard.op_state_scraping',
        'NormalOperation': 'devcard.op_state_normal',
        'ScrapingFaulted': 'devcard.op_state_scraping_faulted',
        'FaultHasOccurred': 'devcard.op_state_fault',
        'NotPresent': 'devcard.op_state_not_present'
    };

    function operatingStateKey(state) {
        return OPERATING_STATE_KEYS[String(state)] || null;
    }

    // ---- Equipment button status display keys ----------------------------------
    // Catalog key for a backend button-status enum name (magic_enum names over
    // Auxillary/Pump/Heater status — see equipment-button.js's header comment for
    // the full per-device-type value list), or null for an unknown value (callers
    // fall back to the raw name). Shared by the dashboard equipment cards and the
    // Detailed view's per-body equipment rows, so both render the same label for
    // the same wire value.
    const BUTTON_STATUS_KEYS = {
        On: 'common.on',
        Off: 'common.off',
        Enabled: 'common.enabled',
        Pending: 'status.pending',
        Unknown: 'common.unknown',
        Running: 'common.running',
        Heating: 'status.heating',
        NotInstalled: 'status.not_installed',
    };

    function buttonStatusKey(status) {
        return BUTTON_STATUS_KEYS[String(status)] || null;
    }

    // Ready-to-render label: translated status, raw fallback for an unknown
    // value, or '--' for no status at all.
    function buttonStatusLabel(status) {
        if (!status) { return '--'; }
        const key = buttonStatusKey(status);
        return key ? window.AquaI18n.t(key) : String(status);
    }

    // ---- Equipment version field labels ----------------------------------------
    // Catalog key for the backend's EquipmentVersionField.label — a small, fixed
    // set of English labels sent verbatim in the /api/equipment "version.fields"
    // array (see json_equipment.cpp's GenerateJson_Equipment_Version). An unknown
    // label (custom equipment) falls back to the raw string, matching every other
    // wire-enum display convention in this app.
    const EQUIPMENT_VERSION_LABEL_KEYS = {
        'Model': 'about.model',
        'Type': 'about.type',
        'Revision': 'about.revision',
    };

    function equipmentVersionLabel(label) {
        if (!label) { return ''; }
        const key = EQUIPMENT_VERSION_LABEL_KEYS[String(label)];
        return key ? window.AquaI18n.t(key) : String(label);
    }

    global.AquaUI = {
        CHEMISTRY_BANDS_KEY,
        CHEMISTRY_BAND_DEFAULTS,
        ACTIVE_STATUS_VALUES,
        isActiveStatus,
        DEVICE_KEYWORDS,
        labelMatchesKeywords,
        swgHealthKey,
        swgReasonKey,
        heaterFaultsLabel,
        operatingStateKey,
        buttonStatusKey,
        buttonStatusLabel,
        chemistryControllerRows,
        lightPatternLabel,
        deviceStateLabel,
        hasLightLevel,
        equipmentVersionLabel
    };
})(typeof window !== 'undefined' ? window : globalThis);

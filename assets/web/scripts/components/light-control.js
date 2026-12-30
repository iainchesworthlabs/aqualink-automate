/**
 * Light control: the level of a dimmer, the colour of a colour light, or the pattern of laminar jets.
 *
 * Only for a light with `light_settable`. The names of the colours come from the panel, in the
 * order of its menu, and stay in English. The panel does not report the colour that a light shows,
 * so the list never shows a current colour.
 */
function lightControl(id) {
    return {
        picked: null,   // the level that the person selected and did not send yet

        get light() { return Alpine.store('pool').buttons.find((b) => b.id === id) || {}; },
        get name() { return this.light.display_label || this.light.label || ''; },
        get isDimmer() { return this.light.light_type === 'Dimmer'; },
        get isLaminar() { return this.light.light_type === 'Laminar'; },
        get colours() { return this.light.light_patterns || []; },
        get level() { return this.picked ?? this.light.brightness_percent ?? 0; },
        get changed() { return this.picked !== null && this.picked !== this.light.brightness_percent; },
        get busy() { return Alpine.store('pool').isCommandInFlight(id); },
        get locked() { return this.busy || !Alpine.store('auth').can('equipment.control.aux', id); },

        pick(value) { this.picked = Number(value); },

        async setLevel() {
            await Alpine.store('pool').setLight(id, { brightness_percent: this.level });
            this.picked = null;
        },

        async setColour(name) {
            if (name) { await Alpine.store('pool').setLight(id, { light_pattern: name }); }
        },
    };
}

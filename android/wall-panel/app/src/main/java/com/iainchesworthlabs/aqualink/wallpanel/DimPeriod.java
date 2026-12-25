package com.iainchesworthlabs.aqualink.wallpanel;

/** The part of the day when the screen is dim. It can continue after midnight. */
final class DimPeriod {
    private DimPeriod() {
    }

    static boolean contains(int from, int until, int minuteOfDay) {
        if (from <= until) {
            return minuteOfDay >= from && minuteOfDay < until;
        }
        return minuteOfDay >= from || minuteOfDay < until;
    }
}

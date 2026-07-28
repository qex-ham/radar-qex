"""Checks that the new runtime layout formulas reduce EXACTLY to the constants the 2.8" firmware
shipped with, and reports what they produce on the 3.5". Mirrors ScreenLayout::Initialise() plus
the anchors that moved out of main/AircraftManager/WeatherManager."""

HEADER_H, FOOTER_H = 34, 46
MODAL_BASE_W, MODAL_BASE_H = 240, 320
LAND_REF_H = 240

LAND_ANCHORS = dict(WIFI_Y=4, TITLE_Y=34, VERSION_Y=60, UPDATE_Y=72, IP_Y=88, CITY_Y=98,
                    QEX_Y=116, SQUAWK_Y=138, SOURCE_ADSB_Y=150, SOURCE_WX_Y=160,
                    WEATHER_TEMP_Y=180, WEATHER_WIND_Y=190, CLOCK_TIME_Y=208,
                    CLOCK_DATE_Y=218, FOOTER_Y=230)


def layout(w, h):
    landscape = w > h
    if landscape:
        radar, rx, ry = h, 0, 0
    else:
        between = h - HEADER_H - FOOTER_H
        radar = min(w, between)
        rx = (w - radar) // 2
        ry = HEADER_H + (between - radar) // 2

    col_w = w - radar
    col_cx = radar + col_w // 2

    # COL_L/COL_R bound a centred content band, not the column edges: the column only gets wide
    # when the radar square gives up room to the heap, and the edge-anchored controls should not
    # drift away from the text centred on COL_CX. On the 2.8" the band is the whole column.
    band = min(col_w, 80 * h // LAND_REF_H)
    band_x = col_cx - band // 2

    out = dict(landscape=landscape, Radar=radar, RadarHalf=radar // 2, RadarX=rx, RadarY=ry,
               PortraitOffX=(w - MODAL_BASE_W) // 2, PortraitOffY=(h - MODAL_BASE_H) // 2,
               COL_X=radar, COL_W=col_w, COL_CX=col_cx,
               COL_L=band_x + 2, COL_R=band_x + band - 2)
    for k, v in LAND_ANCHORS.items():
        out[k] = v * h // LAND_REF_H

    # anchors that used to be hardcoded absolutes in the portrait frame
    out['SOURCE_ROW_Y'] = h - FOOTER_H
    out['QEX_HIT_Y'] = h - 38
    out['QEX_HIT_X'] = (w - 80) // 2
    out['WX_BTN_Y'] = h - 28
    out['WX_BTN_HIT_Y'] = h - 32
    out['BANNER_CLEAR_X'] = w // 2 - 46
    out['LABEL_CLEAR_X'] = w // 2 + 32
    return out


# What the shipped v1.19 firmware used, read off the pre-change source.
EXPECTED_28_PORTRAIT = dict(Radar=240, RadarHalf=120, RadarX=0, RadarY=34,
                            PortraitOffX=0, PortraitOffY=0,
                            SOURCE_ROW_Y=274, QEX_HIT_Y=282, QEX_HIT_X=80,
                            WX_BTN_Y=292, WX_BTN_HIT_Y=288,
                            BANNER_CLEAR_X=74, LABEL_CLEAR_X=152)

EXPECTED_28_LANDSCAPE = dict(Radar=240, RadarX=0, RadarY=0,
                             COL_X=240, COL_W=80, COL_CX=280, COL_L=242, COL_R=318,
                             **LAND_ANCHORS)

fail = 0
for label, (w, h), expected in [
    ('2.8" portrait  240x320', (240, 320), EXPECTED_28_PORTRAIT),
    ('2.8" landscape 320x240', (320, 240), EXPECTED_28_LANDSCAPE),
]:
    got = layout(w, h)
    bad = {k: (v, got[k]) for k, v in expected.items() if got[k] != v}
    print(f'{label}: {"OK - identical to v1.19" if not bad else "MISMATCH " + str(bad)}')
    fail += len(bad)

print()
for label, (w, h) in [('3.5" portrait  320x480', (320, 480)),
                      ('3.5" landscape 480x320', (480, 320))]:
    g = layout(w, h)
    print(f'{label}: radar {g["Radar"]}px at ({g["RadarX"]},{g["RadarY"]}), '
          f'sprite {g["Radar"]**2/1024:.0f} KB, modal shift ({g["PortraitOffX"]},{g["PortraitOffY"]})')
    if g['landscape']:
        print(f'    column x{g["COL_X"]}..{g["COL_X"]+g["COL_W"]} (w={g["COL_W"]}), '
              f'rows {g["WIFI_Y"]}..{g["FOOTER_Y"]}')
    else:
        print(f'    source row y={g["SOURCE_ROW_Y"]}, QEX hit y={g["QEX_HIT_Y"]}, '
              f'banner clear x={g["BANNER_CLEAR_X"]}, label clear x={g["LABEL_CLEAR_X"]}')

# The footer strip must still hold its three rows, and the radar must not collide with them.
print()
for label, (w, h) in [('2.8" portrait', (240, 320)), ('3.5" portrait', (320, 480))]:
    g = layout(w, h)
    bottom = g['RadarY'] + g['Radar']
    print(f'{label}: radar ends y={bottom}, source row y={g["SOURCE_ROW_Y"]} '
          f'-> {"clear" if bottom <= g["SOURCE_ROW_Y"] else "COLLIDES"}')

raise SystemExit(1 if fail else 0)

import board
import digitalio
import time

from config import config
from train_board import TrainBoard
from metro_api import MetroApi, MetroApiOnFireException
from adafruit_display_text import LabelBase

STATIONS = config['stations']
REFRESH_INTERVAL = config['refresh_interval']
SWITCH_INTERVAL = config['switch_interval']

def fetch_all_stations():
    try:
        return MetroApi.fetch_multi_station_predictions(STATIONS)
    except MetroApiOnFireException:
        print('WMATA Api is currently on fire. Trying again later ...')
        return None

active_station = 0
station_predictions = [None] * len(STATIONS)
has_fetched = False

train_board = TrainBoard(lambda: station_predictions[active_station])

last_fetch = -REFRESH_INTERVAL
last_switch = time.monotonic()

while True:
    now = time.monotonic()

    if now - last_fetch >= REFRESH_INTERVAL:
        fetched = fetch_all_stations()
        if fetched is not None:
            station_predictions = fetched
            if not has_fetched:
                has_fetched = True
                last_switch = time.monotonic()
        last_fetch = time.monotonic()
        train_board.render(station_predictions[active_station], STATIONS[active_station]['heading'])

    now = time.monotonic()
    if has_fetched and (now - last_switch >= SWITCH_INTERVAL):
        active_station = (active_station + 1) % len(STATIONS)
        last_switch = now
        train_board.render(station_predictions[active_station], STATIONS[active_station]['heading'])

    time.sleep(0.25)

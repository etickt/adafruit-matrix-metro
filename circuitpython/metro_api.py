import board
import digitalio
import time
from adafruit_matrixportal.network import Network

from config import config
from secrets import secrets

# Keeping a global reference for this
_network = Network(status_neopixel=board.NEOPIXEL)
_primary_ssid = secrets['ssid']

def _ensure_wifi_connected():
    if _network._wifi.is_connected:
        return
    ssids = [_primary_ssid]
    fallback = secrets.get('fallback_ssid')
    if fallback and fallback != _primary_ssid:
        ssids.append(fallback)
    for ssid in ssids:
        try:
            print('Connecting to Wi-Fi SSID:', ssid)
            secrets['ssid'] = ssid
            _network.connect()
            if _network._wifi.is_connected:
                return
        except Exception as e:
            print('Failed to connect to', ssid, ':', e)

class MetroApiOnFireException(Exception):
    pass

class MetroApi:
    def fetch_train_predictions(station_code: str, group: str) -> [dict]:
        return MetroApi._fetch_train_predictions(station_code, group, retry_attempt=0)

    def fetch_multi_station_predictions(stations: list) -> list:
        return MetroApi._fetch_multi_station_predictions(stations, retry_attempt=0)

    def _fetch_train_predictions(station_code: str, group: str, retry_attempt: int) -> [dict]:
        try:
            _ensure_wifi_connected()
            api_url = config['metro_api_url'] + station_code
            train_data = _network.fetch(api_url, headers={
                'api_key': config['metro_api_key']
            }).json()

            print('Received response from WMATA api...')

            trains = filter(lambda t: t['Group'] == group, train_data['Trains'])

            normalized_results = list(map(MetroApi._normalize_train_response, trains))

            return normalized_results
        except Exception as e:
            print('WMATA API fetch error:', e)
            if retry_attempt < config['metro_api_retries']:
                print('Failed to connect to WMATA API. Reattempting...')
                time.sleep(config['refresh_interval'])
                return MetroApi._fetch_train_predictions(station_code, group, retry_attempt + 1)
            else:
                raise MetroApiOnFireException()

    def _fetch_multi_station_predictions(stations: list, retry_attempt: int) -> list:
        try:
            _ensure_wifi_connected()
            station_codes = ','.join([s['code'] for s in stations])
            api_url = config['metro_api_url'] + station_codes
            train_data = _network.fetch(api_url, headers={
                'api_key': config['metro_api_key']
            }).json()

            print('Received multi-station response from WMATA api...')

            all_trains = train_data.get('Trains', [])
            results = []
            for station in stations:
                matching = [
                    MetroApi._normalize_train_response(t)
                    for t in all_trains
                    if t.get('LocationCode') == station['code'] and t.get('Group') == station['group']
                ]
                results.append(matching)
            return results
        except Exception as e:
            print('WMATA API fetch error:', e)
            if retry_attempt < config['metro_api_retries']:
                print('Failed to connect to WMATA API. Reattempting...')
                time.sleep(config['refresh_interval'])
                return MetroApi._fetch_multi_station_predictions(stations, retry_attempt + 1)
            else:
                raise MetroApiOnFireException()

    def _normalize_train_response(train: dict) -> dict:
        line = train['Line']
        destination = train['Destination']
        arrival = train['Min']

        if destination == 'No Passenger' or destination == 'NoPssenger' or destination == 'ssenger':
            destination = 'No Psngr'
        elif destination == 'Greenbelt':
            destination = 'Grnbelt'
        elif destination.startswith('Mt Vernon'):
            destination = 'MtVernSq'
        elif destination.startswith('Franconia') or destination.startswith('Frnconia'):
            destination = 'Frnconia'
        elif destination.startswith('Wiehle'):
            destination = 'Wiehle'
        elif destination.startswith('East Falls') or destination.startswith('E Falls'):
            destination = 'EFallsCh'
        elif destination.startswith('West Falls') or destination.startswith('W Falls'):
            destination = 'WFallsCh'
        elif destination.startswith('National') or destination.startswith('Reagan'):
            destination = 'NatlArpt'

        return {
            'line': line,
            'line_color': MetroApi._get_line_color(line),
            'destination': destination,
            'arrival': arrival
        }

    def _get_line_color(line: str) -> int:
        if line == 'RD':
            return 0xFF0000
        elif line == 'OR':
            return 0xFF5500
        elif line == 'YL':
            return 0xFFFF00
        elif line == 'GR':
            return 0x00FF00
        elif line == 'BL':
            return 0x0000FF
        elif line == 'SV':
            return 0xAAAAAA
        else:
            return 0xAAAAAA

from adafruit_bitmap_font import bitmap_font
from secrets import secrets

config = {
	#########################
	# Network Configuration #
	#########################

	# WIFI Network SSID (loaded from secrets.py)
	'wifi_ssid': secrets['ssid'],

	# WIFI Password (loaded from secrets.py)
	'wifi_password': secrets['password'],

	#########################
	# Metro Configuration   #
	#########################

	# Metro Station Code (F05 = Navy Yard-Ballpark)
	'metro_station_code': 'F05',

	# Metro Train Groups (Group '1' = Northbound toward Greenbelt / Mt Vernon Sq)
	'train_group_1': '1',
	'train_group_2': '1',

	# API Key for WMATA (loaded from secrets.py)
	'metro_api_key': secrets['metro_api_key'],

	#########################
	# Other Values You      #
	# Probably Shouldn't    #
	# Touch                 #
	#########################
	'metro_api_url': 'https://api.wmata.com/StationPrediction.svc/json/GetPrediction/',
	'metro_api_retries': 4,
	'refresh_interval': 20,
	
	# Display Settings
	'matrix_width': 64,
	'num_trains': 3,
	'font': bitmap_font.load_font('lib/5x7.bdf'),

	'character_width': 5,
	'character_height': 7,
	'text_padding': 1,
	'text_color': 0xFF7500,

	'loading_destination_text': 'Loading',
	'loading_min_text': '---',
	'loading_line_color': 0xFF00FF,

	'heading_text': 'LN DEST   MIN',
	'heading_color': 0xFF0000,

	'train_line_height': 6,
	'train_line_width': 2,

	'min_label_characters': 3,
	'destination_max_characters': 8,
}

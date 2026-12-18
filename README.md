ESP8266 Web-Server for W3230-STM8S105
==========

This is a web-server for the W3230-STM8S105 temperature controller. The W3230 contains a 8-pin interface for the ESP8266 and uses the UART (TX and RX, 57600,N,8,1) to send commands to and from the W3230.

This web-server contains the following features:
- A Wifi-Manager that displays a sorted list of all Wifi-stations found.
- A main-page with temperatures gauges, showing temperature of NTC1, NTC2 and the temperature from the One-Wire Sensor. It also shows the current status of the W3230 (e.g. Cooling, heating, Idle) and the temperature setpoint.
- Two charts, one for NTC1 temperature and one for NTC2 temperature, showing logged temperature of up to 5 hours back.
- A chart for the state of the W3230. This chart shows when the W3230 was heating and cooling.
- A parameter page where all parameters of the W3230 can be adjusted.
- A profile page containing Profile data (10 setpoint temperatures and 9 durations in hours) where the profile data can be adjusted. There are a total of 6 profiles available.

Software Development Environment
-----------
- Visual Studio Code with PlatformIO

In order to program the ESP8266, you need to have a ESP8266 programmer with two switches added, one for Reset and one for Program (connected to GPIO0).

Versions
--------
3) This is the asynchronous version of MQTT: esp8266-W3230-V0.16. Use it with W3230-stm8s105c6 V0.17
2) This version has both MQTT and webserver running, but webserver is ASync and MQTT is not: esp8266-W3230-V0.15 and W3230-stm8s105c6 V0.17
1) This version has a finished and working webserver: esp8266-W3230-V0.14 and W3230-stm8s105c6 V0.16

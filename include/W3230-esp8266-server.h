#ifndef W3230ESP8266SERVER_H
#define W3230ESP8266SERVER_H

#include <Arduino.h>
#include <ESPAsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <AsyncMqttClient.h>
#include <LittleFS.h>

#define VERSION       "esp8266-W3230-V0.16"

#define BUFLEN          (200) /* Buffer length for UART input buffer */
#define MAXPARAMS        (19) /* Number of parameters in PAR menu */
#define PROFILE_SIZE     (19) /* Number of values in a temp-time profile */
#define MAXPROFILES       (6) /* Number of Profiles in temp. controller */
#define TOTALPARS     (MAXPROFILES*PROFILE_SIZE + MAXPARAMS) /* Total number of inputs */

void    setup(void);
uint8_t execute_single_command(char *s);
void    loop(void);
void    initFS(void);
String  readFile(fs::FS &fs, const char * path) ;
void    writeFile(fs::FS &fs, const char * path, const char * message);
bool    initWiFi(void);
void    notFound(AsyncWebServerRequest *request);
void    normalWebPages(void);
void    APPages(void);

void    connectToMqtt(void);
void    publishW3230Data(void);
void    publishW3230Info(void);
void    onMqttConnect(bool sessionPresent);
void    onMqttDisconnect(AsyncMqttClientDisconnectReason reason);
void    onMqttMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len, size_t index, size_t total);

#endif
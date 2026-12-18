/********************************************************************************************
 * This is the ESP8266 Webserver for the W3230 temperature controller.
 ********************************************************************************************/
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include "W3230-esp8266-server.h"
#include <ESP8266WiFi.h>
#include <algorithm>

char rs232_buff[BUFLEN];
byte rs232_idx = 0;

// MQTT Client setup
WiFiClient   espClient;
PubSubClient mqttClient(espClient);

AsyncWebServer server(80); // Webserver setup

// Search for parameter in HTTP POST request
const char* PARAM_INPUT_1 = "ssid";
const char* PARAM_INPUT_2 = "pass";
const char* PARAM_INPUT_3 = "host";
const char* PARAM_INPUT_4 = "mqtt_server";
const char* PARAM_INPUT_5 = "mqtt_port";
const char* PARAM_INPUT_6 = "mqtt_user";
const char* PARAM_INPUT_7 = "mqtt_pass";

// Variables to save values from HTML form
String ssid;
String pass;
String hostname;
String mqttServer;
String mqttPort = "1883"; // Default MQTT port
String mqttUser;
String mqttPass;

struct wifis 
{
  String  name;
  int32_t rssi;
}; // struct wifis
wifis wifiList[20]; // List with WiFi stations found
byte  numSsid;      // number of WiFi stations found (max. 20)

// File paths to save input values permanently
const char* ssidPath = "/ssid.txt";
const char* passPath = "/pass.txt";
const char* hostPath = "/host.txt";
const char* mqttServerPath = "/mqtt_server.txt";
const char* mqttPortPath = "/mqtt_port.txt";
const char* mqttUserPath = "/mqtt_user.txt";
const char* mqttPassPath = "/mqtt_pass.txt";

int16_t  pars[MAXPARAMS];
int16_t  prof[MAXPROFILES][PROFILE_SIZE];
boolean  restart = false;
int16_t  t1,t2,ow;   // Temp1, Temp2, One-Wire Temp
uint8_t  hc;         // heating/cooling
uint16_t sp;         // Setpoint temp
uint16_t pid_out;    // PID output value
uint8_t  fan_ctrl;   // Fan control value
uint32_t freeRAM;    // Amount of free RAM in bytes
uint32_t lastMqttReconnectAttempt = 0;
uint8_t  mqttPublishStep = 0;  // 0 = ready/wait, 1..7 = status, 8..11 = info
uint32_t lastMqttStepTime = 0;
uint32_t lastWebRequestTime = 0;
bool     sendInfoAfterStatus = false;

String w3230Ver = "--"; // W3230 controller version

// Function is called when an 'l' response is received from the W3230
void publishW3230Data(void) 
{
  if (!mqttClient.connected()) return;
  mqttPublishStep  = 1;     // Start a sequence of 7 messages
  lastMqttStepTime = 0;     // Send the first message (T1) as soon as web is idle
} // publishW3230Data()

void publishW3230Info() {
  if (!mqttClient.connected()) return;
  if (mqttPublishStep == 0)
  {
    mqttPublishStep = 8;
    lastMqttStepTime = 0;
  } // if
  else sendInfoAfterStatus = true;
} // publishW3230Info()

// Sends 1 value every 250 ms without delay(), pausing briefly during web requests
void handleMqttPublishQueue() {
  if (mqttPublishStep == 0 || !mqttClient.connected()) return;
  if (millis() - lastWebRequestTime < 400) return;

  if (millis() - lastMqttStepTime >= 250) 
  {
    lastMqttStepTime = millis();
    char topic[64] = "";
    char val[48]   = "";
    bool retained  = false;

    switch (mqttPublishStep) 
    {
      case 1: // STATUS 1 - 7
        snprintf(topic, sizeof(topic), "%s/status/T1", hostname.c_str());
        snprintf(val, sizeof(val), "%.1f", t1 * 0.1);
        mqttPublishStep = 2;
        break;
      case 2:
        snprintf(topic, sizeof(topic), "%s/status/T2", hostname.c_str());
        snprintf(val, sizeof(val), "%.1f", t2 * 0.1);
        mqttPublishStep = 3;
        break;
      case 3:
        snprintf(topic, sizeof(topic), "%s/status/OW1", hostname.c_str());
        snprintf(val, sizeof(val), "%.1f", ow * 0.1);
        mqttPublishStep = 4;
        break;
      case 4:
        snprintf(topic, sizeof(topic), "%s/status/sp", hostname.c_str());
        snprintf(val, sizeof(val), "%.1f", sp * 0.1);
        mqttPublishStep = 5;
        break;
      case 5:
        snprintf(topic, sizeof(topic), "%s/status/std", hostname.c_str());
        snprintf(val, sizeof(val), "%d", hc);
        mqttPublishStep = 6;
        break;
      case 6:
        snprintf(topic, sizeof(topic), "%s/status/pid-out", hostname.c_str());
        snprintf(val, sizeof(val), "%d", pid_out);
        mqttPublishStep = 7;
        break;
      case 7:
        snprintf(topic, sizeof(topic), "%s/status/fan", hostname.c_str());
        snprintf(val, sizeof(val), "%d", fan_ctrl);
        if (sendInfoAfterStatus)
        {
          sendInfoAfterStatus = false;
          mqttPublishStep = 8;
        } // if
        else 
        {
          mqttPublishStep = 0;
        } // else
        break;
      case 8: // INFO 8 - 11: retained
        snprintf(topic, sizeof(topic), "%s/info/name", hostname.c_str());
        snprintf(val, sizeof(val), "%s", hostname.c_str());
        retained = true;
        mqttPublishStep = 9;
        break;
      case 9:
        snprintf(topic, sizeof(topic), "%s/info/ip", hostname.c_str());
        snprintf(val, sizeof(val), "%s", WiFi.localIP().toString().c_str());
        retained = true;
        mqttPublishStep = 10;
        break;
      case 10:
        snprintf(topic, sizeof(topic), "%s/info/espver", hostname.c_str());
        snprintf(val, sizeof(val), "%s", VERSION);
        retained = true;
        mqttPublishStep = 11;
        break;
      case 11:
        if (w3230Ver != "--" && w3230Ver.startsWith("W3230")) 
        {
          snprintf(topic, sizeof(topic), "%s/info/stmver", hostname.c_str());
          snprintf(val, sizeof(val), "%s", w3230Ver.c_str());
          retained = true;
        } // if 
        mqttPublishStep = 0;
        break;
      default:
        break;
    } // switch
    if ((topic[0] != '\0') && (val[0] != '\0'))
    {
      mqttClient.publish(topic, val, retained);
    }
  } // if millis()
} // handleMqttPublishQueue()

// Receives incoming MQTT commands (such as a new setpoint)
void mqttCallback(char* topic, byte* payload, unsigned int length) 
{
  char msg[16] = "";
  unsigned int copyLen = (length < sizeof(msg) - 1) ? length : sizeof(msg) - 1;
  memcpy(msg, payload, copyLen);
  msg[copyLen] = '\0';

  char expectedTopic[64];
  snprintf(expectedTopic, sizeof(expectedTopic), "%s/set/sp", hostname.c_str());

  if (!strcmp(topic, expectedTopic)) 
  {
    int16_t newSp = (int16_t)round(atof(msg) * 10.0);
    // Safety check (-50.0 C to 150.0 C) and only send on change
    if (newSp >= -500 && newSp <= 1500 && newSp != (int16_t)sp) 
    {
      int spIndex = PROFILE_SIZE * MAXPROFILES; // Parameter 0 (SP) van p6
      Serial.print("v");
      Serial.print(spIndex);
      Serial.print("=");
      Serial.println(newSp);

      sp = newSp;
      pars[0] = newSp;

      // Send the new setpoint value directly back to Home Assistant
      char stateTopic[64];
      char valStr[16];
      snprintf(stateTopic, sizeof(stateTopic), "%s/status/sp", hostname.c_str());
      snprintf(valStr, sizeof(valStr), "%.1f", sp * 0.1);
      mqttClient.publish(stateTopic, valStr);
    } // if
  } // if
} // mqttCallback()

//----------------------------------------------------------------------------------
// This is the setup() function for the ESP8266.
//----------------------------------------------------------------------------------
void setup(void)
{
  Serial.begin(57600);
  Serial.print("\x0F\x1B(B"); // Reset Tera Term back to standard ASCII

  initFS(); // Init. File-System

  // Load values saved in LittleFS
  ssid = readFile(LittleFS, ssidPath);
  pass = readFile(LittleFS, passPath);
  hostname = readFile(LittleFS, hostPath);
  if (hostname == "") hostname = "W3230-01";

  Serial.print("Connecting to ");
  Serial.println(ssid);

  // 3. Read MQTT-data
  mqttServer = readFile(LittleFS, mqttServerPath);
  mqttPort   = readFile(LittleFS, mqttPortPath);
  if (mqttPort == "") mqttPort = "1883";
  mqttUser   = readFile(LittleFS, mqttUserPath);
  mqttPass   = readFile(LittleFS, mqttPassPath);

  if (mqttServer != "") 
  {
    mqttClient.setServer(mqttServer.c_str(), mqttPort.toInt());
    mqttClient.setCallback(mqttCallback); 
    mqttClient.setSocketTimeout(2);
    mqttClient.setKeepAlive(30);
  } // if

  if (initWiFi())
  {
    normalWebPages();
    ArduinoOTA.setHostname(hostname.c_str());
    ArduinoOTA.begin();                      
  } // if
  else
  {
    APPages();
  } // if
  configTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "nl.pool.ntp.org");
} // setup()

//----------------------------------------------------------------------------------
// This function sends a number of commands to the W3230 temp. controller.
//----------------------------------------------------------------------------------
void sendCommands(void)
{
  static uint8_t  scStd = 0;
  static uint32_t tk;
  static uint8_t  pnr = 0;
  char            s[10];

  switch (scStd)
  {
    case 0: tk = millis() + 1000; // every second
            if (pnr == 0) Serial.println(); // Clear W3230 RX-buffer with an Enter
            if (pnr <= MAXPROFILES) {
              sprintf(s, "p%d", pnr);
            } else {
              sprintf(s, "s0"); // Ask for version after p0..p6
            }
            Serial.println(s);    // send request for Profile 0 to temp. controller
            scStd  = 1;           // delay 1 seconds 
            break;
    case 1: if (millis() >= tk)
            { // request next profile
              if (++pnr > MAXPROFILES + 1)
                   scStd = 2;     // done
              else scStd = 0;     // next profile
            } // if
            break;
    default: break;               // remain here when everything is sent
  } // switch
} // sendCommands()

//----------------------------------------------------------------------------------
// This function executes a single command received via the UART.
//----------------------------------------------------------------------------------
uint8_t execute_single_command(char *s)
{
   if (!s || strlen(s) < 2) return 1;

   const char delim[] = ", ";
   uint8_t    num  = atoi(&s[1]); // convert number in command (until space is found)
   uint8_t    rval = 0;
   uint8_t    i;
   char       s2[40];
   char       *p;
   
   switch (s[0])
   {
     case 'e': 
        if (num > 1) 
           rval = 1;
        else if (!num && strlen(s) == 2)
        { // e0: get date & time
          time_t now = time(nullptr);
          struct tm *ptm = localtime(&now);
          // Only send response if time is synchronised with year >= 2024
          if (ptm != NULL && (ptm->tm_year + 1900) >= 2024 && (ptm->tm_year + 1900) <= 2099) 
          {
            snprintf(s2, sizeof(s2), "e0 %02d-%02d-%04d.%02d:%02d:%02d",
                    ptm->tm_mday, ptm->tm_mon + 1, ptm->tm_year + 1900,
                    ptm->tm_hour, ptm->tm_min, ptm->tm_sec);
            Serial.println(s2);
          } // if
        } // else if
        break;

     //--------------------------------------------------------
     // The data from the W3230 Temperature Controller is sent
     // Every minute to the ESP8266 via the Serial Port.
     //--------------------------------------------------------
     case 'l':
        if (strlen(s) < 4) return 1;
        hc       = num;                // current state of W3230
        p = strtok(&s[3], delim); if (!p) return 1; t1       = atoi(p); // Get the 1st temp.
        p = strtok(NULL, delim);  if (!p) return 1; t2       = atoi(p); // Get the 2nd temp.
        p = strtok(NULL, delim);  if (!p) return 1; ow       = atoi(p); // Get the OW temp.
        p = strtok(NULL, delim);  if (!p) return 1; sp       = atoi(p); // Get the setpoint temp.
        p = strtok(NULL, delim);  if (!p) return 1; pid_out  = atoi(p); // Get the PID output value
        p = strtok(NULL, delim);  if (!p) return 1; fan_ctrl = atoi(p); // Get the fan control value
        publishW3230Data(); // send to Mosquitto Broker!
        break;
        
     //-------------------------------------------------------------------
     // The W3230 Temperature Controller responds to a p0..p6 command
     // (sent in setup()) with a list of values. This is the data 
     // from either the parameters (p6) or from a profile (p0..p5).
     // If any of this data is changed in the W3230, then the profile /
     // parameter data is also sent again and processed here.
     //-------------------------------------------------------------------
     case 'p':
        if (strlen(s) < 4) return 1;
        i = 0;
        p = strtok(&s[3],delim);  // start with first data-value
        if (num < MAXPROFILES)   
        {  // One of the profiles
           while ((i < PROFILE_SIZE) && (p != NULL))
           {  // save all other data-values
              prof[num][i++] = atoi(p);
              p              = strtok(NULL,delim);
           } // while
        } // if
        else if (num == MAXPROFILES)
        { // The parameter section
           while ((i < MAXPARAMS) && (p != NULL))
           {  // save all other data-values
              pars[i++] = atoi(p);
              p         = strtok(NULL,delim);
           } // while
        } // else if
        break;

     case 's': // s0: get version info
        if (!num)
        {
          // Skip "s0 " if response starts with it, otherwise use entire line
          if (!strncmp(s,"s0 ",3)) 
               w3230Ver = String(&s[3]);
          else w3230Ver = String(s);
          w3230Ver.trim(); // Remove possible \r or spaces
          publishW3230Info();
        } // if
        break;

     case 'W': // Response to s0 from W3230
        w3230Ver = String(s);
        w3230Ver.trim();
        publishW3230Info();
        break;

     default: rval = 1; // ERR
              break;
   } // switch
   return rval; 
} // execute_single_command()

//----------------------------------------------------------------------------------
// This is the main loop() function for the ESP8266.
//----------------------------------------------------------------------------------
void loop(void) 
{
  ArduinoOTA.handle();
  if (restart){
    delay(5000);
    ESP.restart();
  } // if
  
  if (Serial.available() > 0)
  {
    byte c = Serial.read();
    if ((rs232_idx < sizeof(rs232_buff)-1) && (c != '\n'))
    {
      if (c == '\r') // CR, 13 end of line
      {
        rs232_buff[rs232_idx] = '\0'; // Null-terminate the string
        execute_single_command(rs232_buff);
        rs232_idx = 0; // Reset index for next command
      } // if
      else
      {
        rs232_buff[rs232_idx++] = c;
      } // else
    } // if
    else rs232_idx = 0; // reset index
  } // if
  else sendCommands(); // only sent commands when receive-buffer is empty

  // MQTT maintenance (only when a server is configured and WiFi is connected)
  if (WiFi.status() == WL_CONNECTED && mqttServer != "") 
  {
    if (!mqttClient.connected()) 
    {
      unsigned long now = millis();
      if ((now - lastMqttReconnectAttempt > 15000) && (now - lastWebRequestTime >= 400)) 
      { // Retry every 15 seconds
        lastMqttReconnectAttempt = now;
        Serial.print("MQTT ");
        char willTopic[64];
        snprintf(willTopic, sizeof(willTopic), "%s/online", hostname.c_str());
        bool connected = false;
        if (mqttUser != "") {
          connected = mqttClient.connect(hostname.c_str(), mqttUser.c_str(), mqttPass.c_str(), willTopic, 0, true, "false");
        } else {
          connected = mqttClient.connect(hostname.c_str(), willTopic, 0, true, "false");
        } // else
        if (connected) 
        {
          lastMqttReconnectAttempt = 0;
          mqttClient.publish(willTopic, "true", true);

          char subTopic[64];
          snprintf(subTopic, sizeof(subTopic), "%s/set/sp", hostname.c_str());
          mqttClient.subscribe(subTopic);
          publishW3230Info();
          Serial.println("connected");
        }
        else 
        {
          Serial.print("failed, rc=");
          Serial.println(mqttClient.state());
        } // else
      } // if
    } else {
      mqttClient.loop();
      handleMqttPublishQueue();
    } // else
  } // if WiFi connected and MQTT server set
  freeRAM = system_get_free_heap_size();
} // loop()

//----------------------------------------------------------------------------------
// This function replaces the placeholder text in the html source with actual data.
// It is used for adding variables to the gauges on the main web-page.
//----------------------------------------------------------------------------------
String wifiMgrProcessor(const String& var)
{
  String html;
  
  if (var == "PLACEHOLDER1")
  {
    // Here we add the combobox with the sorted WiFi access-points found
    html = "";
    for (int i = 0; i < numSsid; i++)
    {
      html += "<option value = \"" + wifiList[i].name + "\">"+ wifiList[i].name + " (" + String(wifiList[i].rssi) + " dBm)</option>";
    } // for i
    html += "</select><BR>";
    return html;
  } // if
  return String();
} // wifiMgrProcessor()

//----------------------------------------------------------------------------------
// This function initializes the ESP8266 File-system, which is LittleFS.
//----------------------------------------------------------------------------------
void initFS(void) 
{
  Serial.print("\nMounting LittleFS:");
  if (!LittleFS.begin()) 
       Serial.println("Error.");
  else Serial.println("OK.");
} // initFS()

//----------------------------------------------------------------------------------
// This function reads a File from LittleFS.
//----------------------------------------------------------------------------------
String readFile(fs::FS &fs, const char * path)
{
  Serial.printf("Reading: %s\r\n", path);

  File file = fs.open(path, "r");
  if (!file || file.isDirectory())
  {
    Serial.println("- failed to open file for reading");
    return String();
  } // if

  String fileContent;
  while (file.available())
  {
    fileContent = file.readStringUntil('\n');
    break;
  } // while
  file.close();
  fileContent.trim(); // Remove any trailing newline or whitespace
  return fileContent;
} // readFile()

//----------------------------------------------------------------------------------
// This function writes a file to LittleFS.
//----------------------------------------------------------------------------------
void writeFile(fs::FS &fs, const char * path, const char * message)
{
  Serial.printf("Writing: %s\r\n", path);

  File file = fs.open(path, "w");
  if (!file)
  {
    Serial.println("- failed to open file for writing");
    return;
  } // if
  if (file.print(message))
       Serial.println("- file written");
  else Serial.println("- write failed");
  file.close();
} // writeFile()

//----------------------------------------------------------------------------------
// This function initializes WiFi
//----------------------------------------------------------------------------------
bool initWiFi(void) 
{
  if (ssid == "" || pass == "")
  {
    Serial.println("Undefined SSID or password");
    return false;
  } // if

  WiFi.mode(WIFI_STA);
  WiFi.hostname(hostname);
  WiFi.begin(ssid.c_str(), pass.c_str());
  if (WiFi.waitForConnectResult() != WL_CONNECTED)
  {
    Serial.println("WiFi Failed!");
    return false;
  } // if
  Serial.println();
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
  return true;
} // initWiFi()

//----------------------------------------------------------------------------------
// This function is executed when a web-page is not found.
//----------------------------------------------------------------------------------
void notFound(AsyncWebServerRequest *request) 
{
  request->send(404, "text/plain", "Not found");
} // notFound()

//----------------------------------------------------------------------------------
// This function initializes the normal web-pages.
//----------------------------------------------------------------------------------
void normalWebPages(void) 
{
  //---------------------------------------------
  // Send web page with input fields to client
  //---------------------------------------------
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
  lastWebRequestTime = millis();
	request->send(LittleFS, "/index.html", "text/html");
  });

  server.serveStatic("/", LittleFS, "/");

  //----------------------------------------------------
  // 1. JSON with all Profiles (0..5) and Parameters (6)
  //----------------------------------------------------
   server.on("/settings.json", HTTP_GET, [](AsyncWebServerRequest *request){
    lastWebRequestTime = millis();
    String json;
    json.reserve(600);
    json = "{\"prof\":[";
    for (uint8_t p = 0; p < MAXPROFILES; p++) 
    {
      json += "[";
      for (uint8_t i = 0; i < PROFILE_SIZE; i++) 
      {
        json += String(prof[p][i]);
        if (i < PROFILE_SIZE - 1) json += ",";
      } // for i
      json += "]";
      if (p < MAXPROFILES - 1) json += ",";
    } // for p
    json += "],\"pars\":[";
    for (uint8_t i = 0; i < MAXPARAMS; i++) 
    {
      json += String(pars[i]);
      if (i < MAXPARAMS - 1) json += ",";
    } // for i
    json += "]}";
    request->send(200, "application/json", json);
  }); // server.on()

  //---------------------------------------------
  // 2. Send a changed value in the background (/set?nr=15&val=200)
  //---------------------------------------------
  server.on("/set", HTTP_GET, [](AsyncWebServerRequest *request)
  {
    lastWebRequestTime = millis();
    if (request->hasParam("nr") && request->hasParam("val")) 
    {
      int i = request->getParam("nr")->value().toInt();
      int16_t parVal = request->getParam("val")->value().toInt();
      if (i >= 0 && i < TOTALPARS) 
      {
        uint8_t prNr  = i / PROFILE_SIZE;
        uint8_t parNr = i % PROFILE_SIZE;
        int16_t oldVal = (i < PROFILE_SIZE * MAXPROFILES) ? prof[prNr][parNr] : pars[parNr];
        if (oldVal != parVal) 
        {
          Serial.print("v");
          Serial.print(i);
          Serial.print("=");
          Serial.println(parVal);
          if (i < PROFILE_SIZE * MAXPROFILES) prof[prNr][parNr] = parVal;
          else pars[parNr] = parVal;
        } // if
      } // if i
    } // if
    request->send(204);
  }); // server.on()

  //-----------------------
  // /data.json Page
  //-----------------------
  server.on("/data.json", HTTP_GET, [](AsyncWebServerRequest *request)
  {
    lastWebRequestTime = millis();
    char json[256];
    snprintf(json, sizeof(json),
      "{\"NAME\":\"%s\",\"T1\":\"%.1f\",\"T2\":\"%.1f\",\"HeatCool\":\"%d\","
      "\"SP\":\"%.1f\",\"OW1\":\"%.1f\",\"RAM\":\"%u\",\"PID\":\"%d\","
      "\"FAN\":\"%d\",\"ESPVER\":\"%s\",\"VER\":\"%s\"}",
      hostname.c_str(), t1 * 0.1, t2 * 0.1, hc, sp * 0.1, ow * 0.1,
      freeRAM, pid_out, fan_ctrl, VERSION, w3230Ver.c_str()
    );
    request->send(200, "application/json", json);

  }); // server.on()

  server.on("/test", HTTP_GET, [](AsyncWebServerRequest *request)
  {
    lastWebRequestTime = millis();
    if (request->hasParam("cmd")) 
    {
      String cmd = request->getParam("cmd")->value();
      char buf[BUFLEN];
      cmd.toCharArray(buf, sizeof(buf));
      uint8_t res = execute_single_command(buf);
      request->send(200, "text/plain", "Executed: " + cmd + " (result=" + String(res) + ")");
    } // if 
    else 
    {
      request->send(400, "text/plain", "Use: /test?cmd=...");
    } // else
  }); // server.on()
  
  // Make sure the form also works with the IP-address
  server.on("/", HTTP_POST, [](AsyncWebServerRequest *request) 
  {
    lastWebRequestTime = millis();
    int params = request->params();
    for (int i = 0; i < params; i++) 
    {
      AsyncWebParameter* p = request->getParam(i);
      if (p->isPost()) 
      {
        if (p->name() == PARAM_INPUT_1 && p->value() != "") writeFile(LittleFS, ssidPath, p->value().c_str());
        if (p->name() == PARAM_INPUT_2 && p->value() != "") writeFile(LittleFS, passPath, p->value().c_str());
        if (p->name() == PARAM_INPUT_3) 
        {
          hostname = (p->value() == "") ? "W3230-01" : p->value();
          writeFile(LittleFS, hostPath, hostname.c_str());
        } // if
        if (p->name() == PARAM_INPUT_4) writeFile(LittleFS, mqttServerPath, p->value().c_str());
        if (p->name() == PARAM_INPUT_5) 
        {
          mqttPort = (p->value() == "") ? "1883" : p->value();
          writeFile(LittleFS, mqttPortPath, mqttPort.c_str());
        } // if
        if (p->name() == PARAM_INPUT_6) writeFile(LittleFS, mqttUserPath, p->value().c_str());
        if (p->name() == PARAM_INPUT_7) writeFile(LittleFS, mqttPassPath, p->value().c_str());
      } // if p->
    } // for i
    restart = true;
    request->send(200, "text/plain", "Saved! ESP8266 is now restarting...");
  }); // server.on()

  server.onNotFound(notFound);
  server.begin();
  Serial.println("HTTP Server started");
} // normalWebPages()

//----------------------------------------------------------------------------------
// This function initializes the web-pages for the Wifi-Manager.
//----------------------------------------------------------------------------------
void APPages(void)
{
    // Connect to Wi-Fi network with SSID and password
    Serial.println("Setting AP (Access Point)");
    // NULL sets an open Access Point
    WiFi.softAP("W3230-WIFI-MANAGER", NULL);

    IPAddress IP = WiFi.softAPIP();
    Serial.print("AP IP address: ");
    Serial.println(IP); 
    
    numSsid = WiFi.scanNetworks();
    if (numSsid > 20) numSsid = 20;

    // print the network number and name for each network found:
    for (int i = 0; i < numSsid; i++) 
    {
      wifiList[i].name = WiFi.SSID(i);
      wifiList[i].rssi = WiFi.RSSI(i);
    } // for i
    std::sort(wifiList, wifiList + numSsid,[] (const wifis &wifi1, const wifis &wifi2)
    {
      if (wifi1.rssi > wifi2.rssi) return true;
      else if (wifi1.rssi == wifi2.rssi)
      {
        if (wifi1.name > wifi2.name) return true;
      } // else if
      return false;
    });

    // Web Server Root URL
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request)
    {
      request->send(LittleFS, "/wifimanager.html", "text/html", false, wifiMgrProcessor);
    });
    
    server.serveStatic("/", LittleFS, "/");
    
    server.on("/", HTTP_POST, [](AsyncWebServerRequest *request) 
    {
      int params = request->params();
      for (int i = 0; i < params; i++)
      {
        AsyncWebParameter* p = request->getParam(i);
        if (p->isPost())
        {
          // HTTP POST ssid value
          if (p->name() == PARAM_INPUT_1) 
          {
            ssid = p->value().c_str();
            Serial.print("SSID set to: ");
            Serial.println(ssid);
            // Write file to save value
            writeFile(LittleFS, ssidPath, ssid.c_str());
          } // if
          // HTTP POST pass value
          if (p->name() == PARAM_INPUT_2) 
          {
            pass = p->value().c_str();
            Serial.print("Password set to: ");
            Serial.println(pass);
            // Write file to save value
            writeFile(LittleFS, passPath, pass.c_str());
          } // if
          if (p->name() == PARAM_INPUT_3) 
          {
            hostname = p->value().c_str();
            Serial.print("Hostname set to: ");
            if (hostname == "") hostname = "W3230-01"; // <-- fallback
            Serial.println(hostname);
            // Write file to save value
            writeFile(LittleFS, hostPath, hostname.c_str());
          } // if
          if (p->name() == PARAM_INPUT_4) 
          {
            mqttServer = p->value();
            writeFile(LittleFS, mqttServerPath, mqttServer.c_str());
          } // if
          if (p->name() == PARAM_INPUT_5) 
          {
            mqttPort = p->value();
            if (mqttPort == "") mqttPort = "1883";
            writeFile(LittleFS, mqttPortPath, mqttPort.c_str());
          } // if
          if (p->name() == PARAM_INPUT_6) 
          {
            mqttUser = p->value();
            writeFile(LittleFS, mqttUserPath, mqttUser.c_str());
          } // if
          if (p->name() == PARAM_INPUT_7) 
          {
            mqttPass = p->value();
            writeFile(LittleFS, mqttPassPath, mqttPass.c_str());
          } // if
        } // if p->
      } // for i
      restart = true;
      request->send(200, "text/plain", "Done. ESP8266 restarting.");
    }); // server.on()
    server.begin();
} // APPages()
  

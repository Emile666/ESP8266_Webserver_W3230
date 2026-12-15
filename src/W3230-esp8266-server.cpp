/********************************************************************************************
 * This is the ESP8266 Webserver for the W3230 temperature controller.
 ********************************************************************************************/
#include <ArduinoOTA.h>
#include "W3230-esp8266-server.h"
#include <ESP8266WiFi.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <algorithm>

char rs232_buff[BUFLEN];
byte rs232_idx = 0;

// Define NTP Client to get time
WiFiUDP        ntpUDP;
NTPClient      timeClient(ntpUDP, "pool.ntp.org");
AsyncWebServer server(80);

// Search for parameter in HTTP POST request
const char* PARAM_INPUT_1 = "ssid";
const char* PARAM_INPUT_2 = "pass";
const char* PARAM_INPUT_3 = "host";

//Variables to save values from HTML form
String ssid;
String pass;
String hostname;

struct wifis {
  String  name;
  int32_t rssi;
}; // struct wifis
wifis wifiList[20]; // List with WiFi stations found
byte  numSsid;      // number of WiFi stations found (max. 20)

// File paths to save input values permanently
const char* ssidPath = "/ssid.txt";
const char* passPath = "/pass.txt";
const char* hostPath = "/host.txt";

IPAddress localIP;
IPAddress localGateway;
IPAddress subnet(255, 255, 0, 0);

int16_t   pars[MAXPARAMS];                 // parameter values retrieved from temp controller
int16_t   prof[MAXPROFILES][PROFILE_SIZE]; // profile data values retrieved from temp controller
boolean   restart = false;

int16_t  t1,t2,ow;   // Temp1, Temp2, One-Wire Temp
uint8_t  hc;         // heating/cooling
uint16_t sp;         // Setpoint temp
uint16_t pid_out;    // PID output value
uint8_t  fan_ctrl;   // Fan control value
uint32_t freeRAM;    // Amount of free RAM in bytes

String w3230Ver = "--"; // Versie van de W3230 controller

//----------------------------------------------------------------------------------
// This is the setup() function for the ESP8266.
//----------------------------------------------------------------------------------
void setup(void)
{
  Serial.begin(57600);

  initFS(); // Init. File-System

  // Load values saved in LittleFS
  ssid = readFile(LittleFS, ssidPath);
  pass = readFile(LittleFS, passPath);
  hostname = readFile(LittleFS, hostPath);
  if (hostname == "") hostname = "W3230-01";

  Serial.print("Connecting to ");
  Serial.print(ssid);
  Serial.print(" with ");
  Serial.println(pass);

  if (initWiFi())
  {
    normalWebPages();
    ArduinoOTA.setHostname(hostname.c_str()); // <-- Voeg toe
    ArduinoOTA.begin();                       // <-- Voeg toe
  }
  else
  {
    APPages();
  }                   // if
  timeClient.begin(); // Initialize a NTPClient to get time
  // Set offset time in seconds to adjust for your timezone, for example:
  // GMT +1 = 3600
  // GMT +8 = 28800
  // GMT -1 = -3600
  // GMT 0 = 0
  timeClient.setTimeOffset(3600);
  setSyncProvider(syncProvider); // Sync millis() with NTP-time
} // setup()

//----------------------------------------------------------------------------------
// This function sends a number of commands to the W3230 temp. controller.
// The W3230 responds by sending the parameter/profile list to the ESP8266.
// The requests are sent every second, to avoid serial buffer overflows.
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
            if (pnr == 0) Serial.println(); // Maak RX-buffer van W3230 eerst leeg met een Enter
            if (pnr <= MAXPROFILES) {
              sprintf(s, "p%d", pnr);
            } else {
              sprintf(s, "s0"); // Vraag versie op na p0..p6
            }
            Serial.println(s);    // send request for Profile 0 to temp. controller
            scStd  = 1;           // delay 1 seconds 
            break;
    case 1: if (millis() >= tk)
            { // request for next profile
              if (++pnr > MAXPROFILES+1)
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
        else if (!num)
        { // e0: get date & time
          timeClient.update();
          unsigned long epochTime = timeClient.getEpochTime();
          // Get a time structure
          struct tm *ptm = gmtime ((time_t *)&epochTime); 
          sprintf(s2,"e0 %02d-%02d-%4d.",ptm->tm_mday, ptm->tm_mon+1, ptm->tm_year+1900);
          Serial.print(s2);
          Serial.println(timeClient.getFormattedTime());
        } // if
        else timeClient.begin(); // e1: init. again
        break;

     //--------------------------------------------------------
     // The data from the W3230 Temperature Controller is sent
     // Every minute to the ESP8266 via the Serial Port.
     //--------------------------------------------------------
     case 'l':
        hc       = num;                // current state of W3230
        p        = strtok(&s[3],delim); // get the first temp.
        t1       = atoi(p);
        p        = strtok(NULL,delim);  // get the second temp.
        t2       = atoi(p);
        p        = strtok(NULL,delim);  // get the OW-temp.
        ow       = atoi(p);
        p        = strtok(NULL,delim);  // get the setpoint
        sp       = atoi(p);
        p        = strtok(NULL,delim);  // get the pid_out value
        pid_out  = atoi(p);
        p        = strtok(NULL,delim);  // get the fan_ctrl value
        fan_ctrl = atoi(p);
        break;
        
     //-------------------------------------------------------------------
     // The W3230 Temperature Controller responds to a p0..p6 command
     // (sent in setup()) with a list of values. This is the data 
     // from either the parameters (p6) or from a profile (p0..p5).
     // If any of this data is changed in the W3230, then the profile /
     // parameter data is also sent again and processed here.
     //-------------------------------------------------------------------
     case 'p':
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
          // Sla "s0 " over als de W3230 daarmee begint, anders hele regel
          if (strncmp(s, "s0 ", 3) == 0) w3230Ver = String(&s[3]);
          else w3230Ver = String(s);
          w3230Ver.trim(); // Verwijder eventuele \r of spaties
        } // if
        break;

     case 'W': // Antwoord op s0 van W3230
        w3230Ver = String(s);
        w3230Ver.trim();
        break;

     default: rval = 1; // ERR
              break;
   } // switch
   return rval; 
} // execute_single_command()

//----------------------------------------------------------------------------------
// This is the main loop() function for the ESP8266.
//----------------------------------------------------------------------------------
void loop(void) {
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
    //Here we add the combobox with the sorted WiFi access-points found
    html  = "";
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
// This function syncs the internal time with the time from the time-server.
//----------------------------------------------------------------------------------
time_t syncProvider(void)
{
  timeClient.update();
  return timeClient.getEpochTime();
} // syncProvider()

//----------------------------------------------------------------------------------
// This function initializes the ESP8266 File-system, which is LittleFS.
//----------------------------------------------------------------------------------
void initFS(void) 
{
  Serial.print("\nMounting LittleFS:");
  if (!LittleFS.begin()) {
    Serial.println("Error.");
  } // if
  else{
    Serial.println("OK.");
  } // else
} // initFS()

//----------------------------------------------------------------------------------
// This function reads a File from LittleFS.
//----------------------------------------------------------------------------------
String readFile(fs::FS &fs, const char * path){
  Serial.printf("Reading: %s\r\n", path);

  File file = fs.open(path, "r");
  if(!file || file.isDirectory()){
    Serial.println("- failed to open file for reading");
    return String();
  }

  String fileContent;
  while(file.available()){
    fileContent = file.readStringUntil('\n');
    break;
  }
  file.close();
  return fileContent;
} // readFile()

//----------------------------------------------------------------------------------
// This function writes a file to LittleFS.
//----------------------------------------------------------------------------------
void writeFile(fs::FS &fs, const char * path, const char * message)
{
  Serial.printf("Writing: %s\r\n", path);

  File file = fs.open(path, "w");
  if(!file){
    Serial.println("- failed to open file for writing");
    return;
  }
  if(file.print(message)){
    Serial.println("- file written");
  } else {
    Serial.println("- write failed");
  }
  file.close();
} // writeFile()

//----------------------------------------------------------------------------------
// This function initializes WiFi
//----------------------------------------------------------------------------------
bool initWiFi(void) 
{
  if (ssid=="" || pass==""){
    Serial.println("Undefined SSID or password");
    return false;
  } // if

  WiFi.mode(WIFI_STA);
  WiFi.hostname(hostname);
  WiFi.begin(ssid.c_str(), pass.c_str());
  if (WiFi.waitForConnectResult() != WL_CONNECTED){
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
void notFound(AsyncWebServerRequest *request) {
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
	request->send(LittleFS, "/index.html", "text/html");
  });

  server.serveStatic("/", LittleFS, "/");

  //----------------------------------------------------
  // 1. JSON met alle profielen (0..5) en parameters (6)
  //----------------------------------------------------
   server.on("/settings.json", HTTP_GET, [](AsyncWebServerRequest *request){
    String json = "{\"prof\":[";
    for (uint8_t p = 0; p < MAXPROFILES; p++) {
      json += "[";
      for (uint8_t i = 0; i < PROFILE_SIZE; i++) {
        json += String(prof[p][i]);
        if (i < PROFILE_SIZE - 1) json += ",";
      }
      json += "]";
      if (p < MAXPROFILES - 1) json += ",";
    }
    json += "],\"pars\":[";
    for (uint8_t i = 0; i < MAXPARAMS; i++) {
      json += String(pars[i]);
      if (i < MAXPARAMS - 1) json += ",";
    }
    json += "]}";
    request->send(200, "application/json", json);
  });

  //---------------------------------------------
  // 2. Ontvang een gewijzigde waarde op achtergrond (/set?nr=15&val=200)
  //---------------------------------------------
  server.on("/set", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("nr") && request->hasParam("val")) {
      int i = request->getParam("nr")->value().toInt();
      int16_t parVal = request->getParam("val")->value().toInt();
      if (i >= 0 && i < TOTALPARS) {
        uint8_t prNr  = i / PROFILE_SIZE;
        uint8_t parNr = i % PROFILE_SIZE;
        int16_t oldVal = (i < PROFILE_SIZE * MAXPROFILES) ? prof[prNr][parNr] : pars[parNr];
        if (oldVal != parVal) {
          Serial.print("v");
          Serial.print(i);
          Serial.print("=");
          Serial.println(parVal);
          if (i < PROFILE_SIZE * MAXPROFILES) prof[prNr][parNr] = parVal;
          else pars[parNr] = parVal;
        }
      }
    }
    request->send(204);
  });

   //-----------------------
  // /data.json Page
  //-----------------------
  server.on("/data.json", HTTP_GET, [](AsyncWebServerRequest *request){
    String html;
    html  = "{\"T1\":\"" + String(t1*0.1) + "\",\"T2\":\"" + String(t2*0.1) + "\",\"HeatCool\":\"" + String(hc) + "\",";
    html += "\"SP\":\"" + String(sp*0.1,1) + "\",\"OW1\":\"" + String(ow*0.1) + "\",\"RAM\":\"" + String(freeRAM) + "\",";
    html += "\"PID\":\"" + String(pid_out) + "\",\"FAN\":\"" + String(fan_ctrl) + "\",";
    html += "\"ESPVER\":\"" + String(VERSION) + "\",";
    html += "\"VER\":\"" + String(w3230Ver) + "\"}";
    request->send(200, "application/json", html);
  });

  server.on("/test", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("cmd")) {
      String cmd = request->getParam("cmd")->value();
      char buf[BUFLEN];
      cmd.toCharArray(buf, sizeof(buf));
      uint8_t res = execute_single_command(buf);
      request->send(200, "text/plain", "Uitgevoerd: " + cmd + " (result=" + String(res) + ")");
    } else {
      request->send(400, "text/plain", "Gebruik: /test?cmd=...");
    }
  });
  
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
    for (int i = 0; i<numSsid; i++) 
    {
      wifiList[i].name = WiFi.SSID(i);
      wifiList[i].rssi = WiFi.RSSI(i);
    } // for i
    std::sort(wifiList,wifiList+numSsid,[] (const wifis &wifi1, const wifis &wifi2)
    {
      if (wifi1.rssi > wifi2.rssi) return true;
      else if (wifi1.rssi == wifi2.rssi)
      {
        if (wifi1.name > wifi2.name) return true;
      } // else if
      return false;
    });

    // Web Server Root URL
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
      request->send(LittleFS, "/wifimanager.html", "text/html", false, wifiMgrProcessor);
    });
    
    server.serveStatic("/", LittleFS, "/");
    
    server.on("/", HTTP_POST, [](AsyncWebServerRequest *request) 
    {
      int params = request->params();
      for (int i=0;i<params;i++)
      {
        AsyncWebParameter* p = request->getParam(i);
        if(p->isPost()){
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
            if (hostname == "") hostname = "W3230-01"; // <-- Veilige fallback
            Serial.println(hostname);
            // Write file to save value
            writeFile(LittleFS, hostPath, hostname.c_str());
          } // if
          //Serial.printf("POST[%s]: %s\n", p->name().c_str(), p->value().c_str());
        } // if
      } // for i
      restart = true;
      request->send(200, "text/plain", "Done. ESP8266 restarting.");
    }); // server.on()
    server.begin();
} // APPages()
  

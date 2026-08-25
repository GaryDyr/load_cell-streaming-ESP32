/*
  The original starting reference is: 
  Hrisko, J. (2019). Arduino Weighing Scale with Load Cell and HX711. Maker Portal.
  https://makersportal.com/blog/2019/5/12/arduino-weighing-scale-with-load-cell-and-hx711
  but it has been heavily modified using the examples from the HX711.h library
  The original has been modified for a 10 kg load cell with HX711 

*/

#include <WiFi.h>
#include <esp8266-google-home-notifier.h>
#include <time.h>
#include <WifiClientSecure.h>
# include <CircularBuffer.h>
#include <HX711.h> // using the Tillart HX711 Library

#define scale_NUM = 10;

const byte hx711_data_pin = 3;
const byte hx711_clock_pin = 2;

float y1 = 20.0; // calibrated mass to be added in grams
long x1 = 0L;
long x0 = 0L;
// the hardcoded delay between reads is 10 ms or a reading roughly every 300 ms
// so reads 3 values a second.
// For continuously changing this will mean a moving average.
float avg_size = 10.0; // amount of averages for each mass measurement


//create HX711 object
HX711 scale;

//create a structure to hold the last scale value and slope
struct scale_info
{
  /* data */
  long scale_factor;
  double slope;
  double deriv;
  double avg;
};
struct scale_info scale0;


//define the circular buffer to be used to hold the scale differences
//note the <> use to indicate template parameters
CircularBuffer<long, scale_NUM> buffer0;



// ******************INTERNET CONNECTION STUFF*****************************************
const char* ssid     = "NETGEAR99";      //"<REPLASE_YOUR_WIFI_SSID>"
const char* password = "cloudycream347"; //<REPLASE_YOUR_WIFI_PASSWORD>"
//*******************END INTERNET CONNECTION STUFF*************************************

//********************TIME RELATED VARIABLES*****************************************
//Set repeat interval between alert messages until water level drops;
// future use bootcount; may be needed with time fcn; store value in RTC memory
// RTC_DATA_ATTR int bootCount = 0; 
unsigned long startTime; //used in testing to check various timing intervals
unsigned long finishTime; // used to hold testing interval time in us
//Variable to store epoch time in RTC memory
RTC_DATA_ATTR unsigned long lastTimeAwake = 0; 
//Variable to hold current epoch time (us)
unsigned long nowTime;
const char* ntpServer = "pool.ntp.org"; 
const long  gmtOffset_sec = -6*3600; //CST time offset
const int   daylightOffset_sec = 3600;
struct tm timeinfo; //output from time.h
int attempts; //used to track connection issues to lan router
int PinStatus;


time_t now;
//******************END TIME RELATED VARIABLES*******************************************


//************GOOGLE SHEETS VARIABLES******************************************************

const int httpsPort = 443; //this is the https port.
WiFiClientSecure gsclient;
//use the Google Script ID, not the Google Sheet ID this was anonymous
const char* host = "https://script.google.com";
String GAS_ID = "AKfycbwuuqsbLlLWjIKHuuw9-4jrqmjpTBz1e19ChfykgauZjHC8vGnk2U86BIQhLLKDS0uuvw";
//const char* host = "https://script.google.com/macros/s/AKfycbwuuqsbLlLWjIKHuuw9-4jrqmjpTBz1e19ChfykgauZjHC8vGnk2U86BIQhLLKDS0uuvw/exec";
//For Test Deployment:
//String GAS_ID = "AKfycbw1QKmwAxyVsIaKZXlNrrlSaIjM70-OmtrTya5LeBKhccQ7Ocamzx9Xacsvct8WGGG6oQ";
//const char* host = "https://script.google.com/macros/s/AKfycbyP-6rqy7tDp9Yb7dDlEfbkwctonauWLc2H06eKa0sV/dev";
//fingerprint not used; using setInsecure
//const char* fingerprint = "46 B2 C3 44 9C 59 09 8B 01 B6 F8 BD 4C FB 00 74 91 2F EF F6";
//************END GOOGLE SHEETS VARIABLES**************************************************


/*
  The original starting reference is: 
  Hrisko, J. (2019). Arduino Weighing Scale with Load Cell and HX711. Maker Portal.
  https://makersportal.com/blog/2019/5/12/arduino-weighing-scale-with-load-cell-and-hx711
  but it has been heavily modified using the examples from the HX711.h library
  The original has been modified for a 10 kg load cell with HX711 
  Nano pins -> HX711 pins 
  Arduino  pin  2 -> HX711 CLK 
  pin 3 -> DOUT 
  5V -> VCC 
  GND -> GND
*/


//************ESP32 PIN AND MISCELANIEOUS ASSIGNMENTS**************************************
//Only RTC IO can be used as a source for external wake
//source. They are pins: 0,2,4,12-15,25-27,32-39.
//RTC_DATA_ATTR int bootCount = 0;
//
//ext0 wakeup is quite specific about how pin defined. 
#define GPIO_PIN_WAKEUP GPIO_NUM_2 // digital wake up; GPIO_NUM_X nomenclature from arduino-esp32 library 
#define EXT_WAKEUP_PIN_BITMASK 0x0000  //  was 0x1000 as example =2^12 in hex; not needed for single trigger
//See https://lastminuteengineers.com/esp32-deep-sleep-wakeup-sources/ for how bit mask works for ext1
//ext1 must use one or more of  RTC GPIOs 32-39 pins.
/*set how sensor history is saved and retrieved
  * output_path:
  1  =     send data to Google Sheet.
  2  =     to Serial Monitor only
*/  
int output_path = 1;
//***********END ESP32 SPECIFIC ASSIGNMENTS**************************************************


//funciton to get time from NTP server pool
void printLocalTime() {
  //this does not get a new NTP time from an NTP server. Instead reads ESP32 RTC time and 
  //configured as desired. What really going on is obscure (to me). Appears configTime 
  //may only set the time offsets and servers. Just what really gets the world time
  //form the ntp servers is unclear...maybe. https://www.esp8266.com/viewtopic.php?p=89714
  //Once configTime is invoked it seems?? the ESP internally may call out to the time
  //server pool on its own, without user intervention. The time is updated probably hourly or so
  //and placed in some format into the ESP RTC space. We access the time through the RTC,
  //using getLocalTime. GetLocalTime is not true world time, unless near the instant after
  //an internal update...I guess. For most stuff the RTC ESP time, is close enough.
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain time");
    return;
  }
  Serial.println(&timeinfo, "%a, %b %d %Y %H:%M:%S"); //abrev. day name, abrev. mon., day of month, 4 digit year, 24 hrs, 0-60 min, 0-60 s
}

unsigned long getEpochTime() {
  //used to get seconds from  01/01/1970
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain time");
    return 0;
  }
  //get the epoch time (sec since 1970
  
  time(&now);
  //Serial.println(now);
  return now;
}
void getData() (


};

//send trigger data to google sheet
void sendData(int read_out) {
  Serial.print("connecting to Google Script: ");
  Serial.println(host);
  String string_pstate = String(read_out);
  Serial.print("Read out status = ");
  Serial.println(string_pstate);
  //if not setting setInsecure; we have to get fingerprint, which changes regularly, and is unacceptable.
  gsclient.setInsecure();  // weakens security a bit.
  String url = String("/macros/s/") + String(GAS_ID) + String("/exec?status=") + string_pstate;
 //String url = String("/macros/s/") + String(GAS_ID) + String("/dev?status=") + string_pstate; //for testing
  Serial.print("requesting ");
  Serial.println(url);
  if (!gsclient.connect("script.google.com", httpsPort)) {
    Serial.println("Connection to script failed");
    //gsclient.stop();
    return;
  }
 /* don"t use fingerprint, should work without it if using insecure
  if (gsclient.verify(fingerprint, host)) {
    Serial.println("certificate matches");
  } else {
    Serial.println("certificate doesn"t match");
  }
  //GET is used to request data, and uses a simple query string format after the "?"
 */
   gsclient.print(String("GET ") + url + " HTTP/1.1\r\n" +
                 "Host: " + "script.google.com" + "\r\n" +
                 "User-Agent: BuildFailureDetectorESP8266\r\n" + 
                 "Connection: close\r\n\r\n");
  Serial.println("request sent");
  while (gsclient.connected()) {
    String line = gsclient.readStringUntil('\n');
    if (line == "\r") {
      Serial.println("headers received");
      break;
    }
  }
  String line = gsclient.readStringUntil('\n');
  Serial.print("reply was: ");
  Serial.println(line);
  //For whatever reason, initially saw "state", but later code was 287
  //According to HTTP registry codesin range 2xx are success.
    if (line.startsWith("{\"state\":\"success\"") || (line.startsWith("2"))) {
    Serial.println("Data transfer successfull!");
  } else {
    Serial.println("Data transfer failed");
  }
  Serial.println("closing connection");
  gsclient.println(" Connection: close"); 
  gsclient.stop();
}

void scaleRead(struct scale_info &s, CircularBuffer<long, scale_NUM> &b,) {
  long t0;
  long tx;
 //get the time and next scale value. place in FIFO bubber; 
  t0 = millis();
  
  //calculate and update slope in scale_info struct
  long scale_value;
  
  scale_value = scale.read();
  //push to buffer0
  b.push(scale_value - s.scale_factor);
  Serial.print("s.scale_factor: ");
  Serial.println(s.scale_factor);
  calcSlope(s, b, scale_NUM); //update struct scale_info
  s.scale_factor =scale_value; 
}

void calcSlope(scale_info &p0,  CircularBuffer<long, scale_NUM> &a_buff, int pnum) {
  //scale_info is the data holder, as struct (see snsr0, etc), for a sensor
  //a_buffer is the circular FIFO buffer holding 10 successive scales
  //calc slope of linear line; use general formula
  //pnum is buffer size; one more than the succesive scale differences
  //for buffer of size 5, scales = 5, xsum = 6; x2sum = 14;
  //using 10 scale FIFO buffer
  //Calculate least squares regression line; use precalculated sum of x and sum of x^2
  double xsum=45, x2sum=285 ,ysum=0 ,xysum=0;   //variables for sums
  for (int m=0; m < pnum-1; m++) {
    ysum=ysum + a_buff[m];                        
      xysum=xysum + m*a_buff[m];       
  }
}  

//setup
void setup() {

  unsigned long tdiff;
  // if we need to store the time, this is how:
  //RTC_DATA_ATTR time_t now;
  //RTC_DATA_ATTR uint64_t Mics = 0;
  //RTC_DATA_ATTR struct tm * timeinfo;
  
  //declare ext0 trigger pin, so we can read state later
  pinMode(GPIO_PIN_WAKEUP, INPUT);
  //Deal with LED pins
  //MELIFE ESP32 HAS POWER LED, BUT NOT 2ND LED
  //pinMode(LED_BUILTIN, OUTPUT); // not sure this works anyway.
  //digitalWrite(LED_BUILTIN, HIGH); // 
  //digitalWrite(LED_PIN2, LOW);
  Serial.begin(115200);
  Serial.print("connecting to WiFi");
  attempts = 0;
  WiFi.mode(WIFI_STA);
  startTime = micros(); 
  WiFi.begin(ssid, password);
  
  #define button 5
  boolean buttonState;
  pinMode(button,INPUT_PULLUP);
  
  //Connect to router/lan
  //allow up to 10 attempts to connect  @ 250ms = 5s to get connected.
  while ((WiFi.status() != WL_CONNECTED) && (attempts <= 10)) {
    delay(500); //may be less, but play it safe
    Serial.print(".");
    ++attempts;
    //Connection not established in 5s, put to sleep and hope next cycle works.  
    if (attempts == 15) {
      Serial.println("Failed to connect to router. Going back to sleep.");
      digitalWrite(GPIO_PIN_WAKEUP, HIGH);
      esp_sleep_enable_ext0_wakeup(GPIO_PIN_WAKEUP,0); //1 = High, 0 = Low numbers can be 
      //next should bypass rest of code
      esp_deep_sleep_start();
      break;
    }
  }
  //get time to check how long it took to connect to router
  finishTime = micros() - startTime;
  Serial.println("");
  Serial.print("I am awake. Connected with IP address: ");
  Serial.println(WiFi.localIP());  //Print the local IP
  Serial.print("; time to connect (us) was: ");
  Serial.print(finishTime);
  Serial.print(", in ");
  Serial.print(attempts);
  Serial.println(" attempts.");
  //found that for my lan took less than 1 s with at most 2 attemps to connect, but that is with 500 ms delay. 
  
  //get NTP time and how long to get time, it is the basis of how often we can send
  //emails
  startTime = micros();
  //init and fill ESP RTC memory with the latest NTP time from the server pool
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer); 
  //check and get the time from the RTC
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain NTP time");
    //So do we just continue? We don"t need the time to continue as alert. 
    //return; 
  }  
  finishTime = micros() - startTime;
  Serial.print("NTP access Time, us: ");
  Serial.println(finishTime);
  printLocalTime(); //prints last NTP time that was stored.
  //the config and getLocalTime process too a max of 150 ms, although average is about 70 ms.
  
  //get current Epoch time to compare with the lastTimeAwake in RTC memory
  nowTime = getEpochTime(); //access the last local time configured in RTC, i.e, now()
  if (nowTime != 0) {
     Serial.print("epoch time stored in RTC: ");
    Serial.println(lastTimeAwake);
  }
  
   
  Serial.print("pin status is: ");
  Serial.println(PinStatus); 
  delay(1000); //time to display stuff
  buttonState = digitalRead(button);
  //Start the data collection process. 
  while (buttonState == 0) { 
    buttonState = digitalRead(button);
    scaleRead();
  }
  switch (output_path) {
    case 1:
      sendData(1);
      break;
    case 2:
      sendData(1);
   }


  //Store the current epoch time in RTC memory; this works because waking from sleep, not from cold start
  if (nowTime >= 0) {
    lastTimeAwake = getEpochTime();
  }
  //configure the wake up source
  digitalWrite(GPIO_PIN_WAKEUP, HIGH); //NOT SURE THIS IS NEEDED, BUT DID NOT HURT
  delay(20);
  esp_sleep_enable_ext0_wakeup(GPIO_PIN_WAKEUP,0); //0 = LOW pin; WAKE UP..WATER HIGH 
  //If you were to use ext1, you would use it like...
  //esp_sleep_enable_ext1_wakeup(BUTTON_PIN_BITMASK,ESP_EXT1_WAKEUP_ANY_HIGH);
  delay(1000);
  esp_deep_sleep_start();
  Serial.println("This line will never be printed...hopefully");
} //close setup

void loop() {
  // No code here, trigger externally
  //ekse if using a button pin to start
  
  }

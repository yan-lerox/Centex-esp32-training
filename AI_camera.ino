#include "esp_camera.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h> 
#include <WebServer.h>  
#include <ArduinoJson.h> 

// These are the AI-Thinker ESP32-CAM pins.
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// --- CONFIGURATION ---
const char* ssid = " ";        // <<--- REPLACE
const char* password = " "; // <<--- REPLACE (Ensure this is correct)
const char* gemini_api_key = " "; // <<--- REPLACE (Ensure this is correct)

WebServer server(80); // <-- Initialize the synchronous server

// Global variable to hold the last Gemini result for the UI
String geminiResult = "Waiting for capture...";

// Function Prototypes
void handleRoot();
void handleJpgStream();
void handleCapture();
void handleGeminiRequest();
bool initCamera();
String base64Encode(const uint8_t* data, size_t len);
String getGeminiResponse(const String& base64Image);


void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);
  Serial.println();

  if (!initCamera()) {
    Serial.println("Camera Init Failed");
    return;
  }

  WiFi.begin(ssid, password);
  WiFi.setSleep(false);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected");
  Serial.print("Camera Ready! IP address: ");
  Serial.println(WiFi.localIP());

  // Setup Web Server Routes
  server.on("/", HTTP_GET, handleRoot);                   
  server.on("/stream", HTTP_GET, handleJpgStream);        // MJPEG Stream (Now pointing to the working handler)
  server.on("/capture", HTTP_GET, handleCapture);         // Single capture for Base64
  server.on("/gemini", HTTP_POST, handleGeminiRequest);   // Gemini API processing
  
  server.begin();
  Serial.println("HTTP server started");
}

void loop() {
  // Loop handles all server client connections for the synchronous server
  server.handleClient();
}

// --- CAMERA FUNCTIONS ---

bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG; 
  config.grab_mode = CAMERA_GRAB_LATEST;
  config.jpeg_quality = 10;
  config.fb_count = 2; 

  if (psramFound()) {
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
  } else {
    config.fb_location = CAMERA_FB_IN_DRAM;
  }

  // --- USE YOUR DESIRED RESOLUTION (QVGA is 320x240) ---
  config.frame_size = FRAMESIZE_240X240; 
  // --------------------------------------------------------
  
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed with error 0x%x", err);
    return false;
  }

  sensor_t * s = esp_camera_sensor_get();
  s->set_vflip(s, 0); 
  s->set_hmirror(s, 0); 
  s->set_framesize(s, FRAMESIZE_240X240); // Ensure sensor is also set

  return true;
}

// --- WEB SERVER HANDLERS ---

// Main HTML page (with inline CSS for guaranteed styling)
void handleRoot() {
  // Use the global geminiResult to update the status box when the page loads
  String initial_result = "Gemini AI will describe the object here...";
  String initial_status = "Ready.";
  
  // The JS will handle the rest, but we keep the global for initial display.
  // NOTE: I've updated the script to handle the button state better.

  String html_content = R"rawliteral(
    <!DOCTYPE html>
    <html>
    <head>
        <title>ESP32 AI Camera with Gemini</title>
        <meta name="viewport" content="width=device-width, initial-scale=1.0">
        <style>
            body { font-family: sans-serif; text-align: center; margin: 0; padding: 20px; background-color: #f0f0f0; }
            h2 { color: #333; }
            #img-container { margin: 20px auto; border: 2px solid #ccc; max-width: 320px; }
            #camera-stream { width: 100%; display: block; }
            #captured-image { width: 100%; display: none; }
            .button-group { margin: 20px 0; }
            button { padding: 10px 20px; font-size: 16px; margin: 5px; cursor: pointer; border: none; border-radius: 5px; transition: background-color 0.3s; }
            #capture-btn { background-color: #007bff; color: white; }
            #send-btn { background-color: #28a745; color: white; display: none; }
            #reset-btn { background-color: #dc3545; color: white; display: none; }
            button:hover { opacity: 0.8; }
            #result-box { background-color: white; border: 1px solid #ddd; padding: 15px; margin-top: 20px; border-radius: 8px; min-height: 40px; text-align: left; }
            #status { font-weight: bold; color: #ffc107; margin-top: 10px; }
        </style>
    </head>
    <body>
        <h2>ESP32 AI Camera with Gemini</h2>
        <div id="img-container">
            <img id="camera-stream" src="/stream" onerror="this.onerror=null; this.src='data:image/gif;base64,R0lGODlhAQABAAD/ACwAAAAAAQABAAACADs='" />
            <img id="captured-image" />
        </div>
        
        <div class="button-group">
            <button id="capture-btn" onclick="captureImage()">Capture</button>
            <button id="send-btn" onclick="sendToGemini()">Send to Gemini</button>
            <button id="reset-btn" onclick="resetStream()">Reset</button>
        </div>
        
        <div id="status">)rawliteral" + initial_status + R"rawliteral(</div>
        <div id="result-box">)rawliteral" + initial_result + R"rawliteral(</div>

        <script>
            let capturedImageBase64 = null;
            const streamImg = document.getElementById('camera-stream');
            const capturedImg = document.getElementById('captured-image');
            const captureBtn = document.getElementById('capture-btn');
            const sendBtn = document.getElementById('send-btn');
            const resetBtn = document.getElementById('reset-btn');
            const resultBox = document.getElementById('result-box');
            const statusDiv = document.getElementById('status');

            // Function to force a stream reload if it appears blank
            function checkStream() {
                // If the stream image is visible, try reloading its source
                if (streamImg.style.display !== 'none') {
                    // This forces the browser to re-request the /stream endpoint
                    const currentSrc = streamImg.src;
                    streamImg.src = ''; 
                    streamImg.src = currentSrc;
                }
            }

            function captureImage() {
              // Stop MJPEG stream (disconnect the /stream endpoint)
              streamImg.src = '';
              streamImg.style.display = 'none';
              statusDiv.innerText = "Stopping stream...";

              // Wait for browser to fully disconnect (then take snapshot)
              setTimeout(() => {
                  statusDiv.innerText = "Capturing...";
                  fetch('/capture')
                      .then(response => response.text())
                      .then(base64Data => {
                          capturedImageBase64 = base64Data;

                          // Display the captured image
                          capturedImg.src = 'data:image/jpeg;base64,' + capturedImageBase64;
                          capturedImg.style.display = 'block';

                          // Button and UI state
                          captureBtn.style.display = 'none';
                          sendBtn.style.display = 'inline-block';
                          resetBtn.style.display = 'inline-block';
                          statusDiv.innerText = "Image Captured. Ready to Send.";
                          resultBox.innerText = "Gemini AI will describe the object here...";
                      })
                      .catch(error => {
                          console.error('Error capturing image:', error);
                          statusDiv.innerText = "Capture FAILED!";
                      });
              }, 400); // 400ms delay lets browser close stream connection
            }

            function resetStream() {
              capturedImageBase64 = null;
              capturedImg.src = '';
              capturedImg.style.display = 'none';

              // Restart MJPEG stream
              streamImg.src = '/stream';
              streamImg.style.display = 'block';

              // Reset buttons/status
              captureBtn.style.display = 'inline-block';
              sendBtn.style.display = 'none';
              resetBtn.style.display = 'none';
              statusDiv.innerText = "Ready.";
              resultBox.innerText = "Gemini AI will describe the object here...";
            }

            function sendToGemini() {
                if (!capturedImageBase64) {
                    alert('Please capture an image first!');
                    return;
                }

                statusDiv.innerText = "Sending to Gemini AI... (This may take up to 30 seconds)";
                sendBtn.disabled = true;

                fetch('/gemini', {
                    method: 'POST',
                    headers: {
                        'Content-Type': 'application/x-www-form-urlencoded'
                    },
                    body: 'image_data=' + encodeURIComponent(capturedImageBase64)
                })
                .then(response => response.text())
                .then(resultText => {
                    resultBox.innerText = resultText;
                    statusDiv.innerText = "Gemini AI Response Received!";
                })
                .catch(error => {
                    console.error('Gemini Request Error:', error);
                    resultBox.innerText = 'ERROR: Could not get response from Gemini.';
                    statusDiv.innerText = "Request FAILED!";
                })
                .finally(() => {
                    sendBtn.disabled = false;
                });
            }
            
            // --- Auto-start attempts on page load ---
            setTimeout(checkStream, 500); 
        </script>
    </body>
    </html>
  )rawliteral";
  server.send(200, "text/html", html_content);
}

void handleJpgStream() {
  WiFiClient client = server.client();
  String response = "HTTP/1.1 200 OK\r\n";
  response += "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n\r\n";
  client.print(response);

  while (client.connected()) {
    camera_fb_t * fb = esp_camera_fb_get();
    if (!fb) {
      delay(100);
      continue;
    }

    client.printf("--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", fb->len);
    client.write(fb->buf, fb->len);
    client.print("\r\n");
    esp_camera_fb_return(fb);

    // To avoid overwhelming the client/browser, add a small delay
    delay(50);

    // Optional: break after a certain number of frames, or on error/timeout
    if (!client.connected()) break;
    yield(); // allow server to handle other clients in cooperative mode
  }
}


// Single-shot capture handler for the "Capture" button (returns Base64 text)
void handleCapture() {
  camera_fb_t * fb = esp_camera_fb_get();
  if (!fb) {
    server.send(503, "text/plain", "Camera capture failed");
    return;
  }
  
  // Encode the JPEG data to Base64
  String base64String = base64Encode(fb->buf, fb->len);
  
  esp_camera_fb_return(fb);
  
  // Send only the base64 string back
  server.send(200, "text/plain", base64String);
}


// Handler to process the Gemini API request
void handleGeminiRequest() {
  if (server.method() != HTTP_POST || !server.hasArg("image_data")) {
    server.send(400, "text/plain", "Bad Request");
    return;
  }

  String base64Image = server.arg("image_data");
  String result = getGeminiResponse(base64Image);

  server.send(200, "text/plain", result);
}

// --- GEMINI API AND UTILITY FUNCTIONS ---

String markdownToSimpleText(const String& md) {
    String text = md;

    int startBold = -1;
    while ((startBold = text.indexOf("**", startBold + 1)) != -1) {
        int endBold = text.indexOf("**", startBold + 2);
        if (endBold == -1) break;
        
        String boldText = text.substring(startBold + 2, endBold);
        String upperText = boldText;
        upperText.toUpperCase();

        text = text.substring(0, startBold) + "**" + upperText + "**" + text.substring(endBold + 2);
        startBold = startBold + 4 + upperText.length();
    }

    // Convert double underscores __bold__ similarly
    startBold = -1;
    while ((startBold = text.indexOf("__", startBold + 1)) != -1) {
        int endBold = text.indexOf("__", startBold + 2);
        if (endBold == -1) break;

        String boldText = text.substring(startBold + 2, endBold);
        String upperText = boldText;
        upperText.toUpperCase();

        text = text.substring(0, startBold) + "**" + upperText + "**" + text.substring(endBold + 2);
        startBold = startBold + 4 + upperText.length();
    }

    // Convert line breaks (\n or \r\n) to actual new lines
    text.replace("\\n", "\n");
    text.replace("\\r\\n", "\n");

    // Remove other markdown symbols without destroying text:
    text.replace("*", "");  // single *
    text.replace("_", "");  // single _
    text.replace("`", "");  // backticks
    text.replace("[", "");
    text.replace("]", "");
    text.replace("(", "");
    text.replace(")", "");
    text.replace("#", "");
    text.replace(">", "");

    return text;
}

// Function to call the Gemini API
String getGeminiResponse(const String& base64Image) {
  WiFiClientSecure client;
  client.setInsecure();
  
  HTTPClient http;

  String url = "https://generativelanguage.googleapis.com/v1/models/gemini-2.5-flash:generateContent?key=";
  url += gemini_api_key;
  
  if (!http.begin(client, url)) {
    Serial.println("HTTP begin failed");
    return "ERROR: HTTP begin failed";
  }
  
  // *** CRITICAL FIX: Set a long timeout for the Gemini processing (30 seconds) ***
  http.setTimeout(30000); 

  // Construct the JSON payload for the Gemini API
  String payload = "{\"contents\":[{\"parts\":[";
  payload += "{\"text\":\"What is this object (in one word) ? \n describe it in only ONE line.\"},";
  payload += "{\"inlineData\":{\"mimeType\":\"image/jpeg\",\"data\":\"";
  payload += base64Image;
  payload += "\"}}";
  payload += "]}]}";

  Serial.println("Sending request to Gemini...");
  
  http.addHeader("Content-Type", "application/json");

  int httpResponseCode = http.POST(payload);

  String response = "ERROR: No response received.";
  if (httpResponseCode > 0) {
    Serial.printf("HTTP Response code: %d\n", httpResponseCode);
    response = http.getString();
    response = markdownToSimpleText(response);
    
    if (httpResponseCode == HTTP_CODE_OK) {
      // Simple JSON parsing to extract the text
      int start = response.indexOf("\"text\": \"");
      if (start != -1) {
        start += 9; 
        int end = response.indexOf("\"", start);
        if (end != -1) {
          response = response.substring(start, end);
        } else {
          response = "ERROR: Failed to parse Gemini response text (missing end quote).";
        }
      } else {
         response = "ERROR: No 'text' field found in Gemini response.";
      }
    } else {
      response = "ERROR: HTTP error code " + String(httpResponseCode) + ". Response: " + response;
      Serial.println(response);
    }
  } else {
    response = "ERROR: HTTP POST failed: " + http.errorToString(httpResponseCode);
    Serial.println(response);
  }

  http.end();
  return response;
}

// Simple Base64 encoding utility
String base64Encode(const uint8_t* data, size_t len) {
    static const char* encoding = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    String encoded_string;
    unsigned int i;
    
    for (i = 0; i < len; i += 3) {
        uint32_t octet_a = i < len ? data[i] : 0;
        uint32_t octet_b = (i + 1) < len ? data[i + 1] : 0;
        uint32_t octet_c = (i + 2) < len ? data[i + 2] : 0;
        
        uint32_t triple = (octet_a << 16) | (octet_b << 8) | octet_c;

        encoded_string += encoding[(triple >> 18) & 0x3F];
        encoded_string += encoding[(triple >> 12) & 0x3F];
        encoded_string += ((i + 1) < len) ? encoding[(triple >> 6) & 0x3F] : '=';
        encoded_string += ((i + 2) < len) ? encoding[triple & 0x3F] : '=';
    }
    
    return encoded_string;
}
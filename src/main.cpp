#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#define LED_BUILTIN 2

#ifndef WIFI_SSID
#define WIFI_SSID "AndroidAP"
#endif

#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "hoshimimiyabi"
#endif

#ifndef FIRMWARE_URL
#define FIRMWARE_URL "https://github.com/harindu-cell/TB_fw/releases/download/v1.0.0/esp_blink.ino.bin"
#endif

// WiFi credentials
const char *ssid = WIFI_SSID;
const char *password = WIFI_PASSWORD;

// GitHub release URL for firmware binary
const char *firmwareUrl = FIRMWARE_URL;

// Failure protection constants
const int MAX_RETRY_ATTEMPTS = 3;
const unsigned long WIFI_TIMEOUT = 30000; // 30 seconds
const unsigned long HTTP_TIMEOUT = 60000; // 60 seconds
const int MIN_FIRMWARE_SIZE = 100000; // 100KB minimum
const int MAX_FIRMWARE_SIZE = 2000000; // 2MB maximum
const int MAX_BOOT_FAILURES = 3;

// Update state tracking
Preferences preferences;

enum UpdateState {
  STATE_IDLE = 0,
  STATE_DOWNLOADING = 1,
  STATE_VALIDATING = 2,
  STATE_UPDATING = 3,
  STATE_SUCCESS = 4,
  STATE_FAILED = 5
};

// Function prototypes
void performOTAUpdate();
bool connectWiFi(unsigned long timeout);
void saveUpdateState(UpdateState state);
UpdateState getUpdateState();
void incrementBootCount();
int getBootCount();
void resetBootCount();
void handleUpdateFailure(const char* reason);

void setup()
{
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n\n=== Starting OTA Update System ===");
  pinMode(LED_BUILTIN, OUTPUT);

  // Initialize storage for update state tracking
  preferences.begin("ota", false);

  // Check boot count for failure detection
  incrementBootCount();
  int bootCount = getBootCount();
  Serial.printf("Boot count: %d\n", bootCount);

  // If too many boot failures, stay in safe mode
  if (bootCount >= MAX_BOOT_FAILURES) {
    Serial.println("WARNING: Multiple boot failures detected!");
    Serial.println("Entering safe mode - OTA updates disabled");
    saveUpdateState(STATE_FAILED);
    resetBootCount();
    
    // Ensure WiFi is connected before attempting update
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi disconnected, attempting reconnection...");
      if (!connectWiFi(WIFI_TIMEOUT)) {
        Serial.println("Failed to reconnect - skipping update check");
        return;
      }
    }
    
    // Flash LED rapidly to indicate safe mode
    for (int i = 0; i < 10; i++) {
      digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
      delay(200);
    }
  }

  // Check previous update state
  UpdateState lastState = getUpdateState();
  if (lastState == STATE_UPDATING) {
    Serial.println("WARNING: Previous update did not complete successfully!");
    handleUpdateFailure("Update interrupted");
  } else if (lastState == STATE_SUCCESS) {
    Serial.println("Previous update completed successfully!");
    resetBootCount(); // Reset boot count after successful operation
  }

  // Connect to WiFi with timeout
  if (!connectWiFi(WIFI_TIMEOUT)) {
    Serial.println("Failed to connect to WiFi - will retry later");
  } else {
    Serial.println("Connected to WiFi successfully");
    // Reset boot count after successful WiFi connection
    resetBootCount();
  }

  saveUpdateState(STATE_IDLE);
}

void loop()
{
  // Check for OTA update every 10 seconds (adjust as needed)
  static unsigned long lastCheck = 0;
  if (millis() - lastCheck > 10000)
  {
    lastCheck = millis();
    
    // Ensure WiFi is connected before attempting update
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi disconnected, attempting reconnection...");
      if (!connectWiFi(WIFI_TIMEOUT)) {
        Serial.println("Failed to reconnect - skipping update check");
        return;
      }
    }
    
    performOTAUpdate();
  }
  digitalWrite(LED_BUILTIN, HIGH);
  delay(1000);
}

void performOTAUpdate()
{
  Serial.println("\n--- Checking for OTA update ---");

  int retryCount = 0;
  bool updateSuccess = false;

  while (retryCount < MAX_RETRY_ATTEMPTS && !updateSuccess) {
    if (retryCount > 0) {
      Serial.printf("Retry attempt %d of %d\n", retryCount + 1, MAX_RETRY_ATTEMPTS);
      delay(2000); // Wait before retry
    }

    saveUpdateState(STATE_DOWNLOADING);

    WiFiClientSecure client;
    client.setInsecure(); // Skip certificate verification for HTTPS
    client.setTimeout(HTTP_TIMEOUT / 1000); // Set timeout
    
    HTTPClient http;
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    http.setTimeout(HTTP_TIMEOUT);
    
    if (!http.begin(client, firmwareUrl)) {
      handleUpdateFailure("Failed to begin HTTP connection");
      retryCount++;
      continue;
    }

    int httpCode = http.GET();

    if (httpCode == HTTP_CODE_OK)
    {
      String location = http.getLocation();
      Serial.printf("Final URL: %s\n", location.c_str());
      int contentLength = http.getSize();
      Serial.printf("Firmware size: %d bytes\n", contentLength);

      // Validate firmware size
      if (contentLength < MIN_FIRMWARE_SIZE) {
        handleUpdateFailure("Firmware size too small");
        http.end();
        break; // Don't retry for invalid firmware
      }

      if (contentLength > MAX_FIRMWARE_SIZE) {
        handleUpdateFailure("Firmware size too large");
        http.end();
        break; // Don't retry for invalid firmware
      }

      saveUpdateState(STATE_VALIDATING);

      // Check if there's enough space
      if (!Update.begin(contentLength))
      {
        handleUpdateFailure("Not enough space for OTA update");
        Update.printError(Serial);
        http.end();
        break; // Don't retry if not enough space
      }

      saveUpdateState(STATE_UPDATING);
      Serial.println("Starting OTA update...");
      
      // Enable MD5 check if available
      String md5 = http.header("x-amz-meta-md5");
      if (md5.length() > 0) {
        Update.setMD5(md5.c_str());
        Serial.printf("MD5 checksum: %s\n", md5.c_str());
      }

      WiFiClient *stream = http.getStreamPtr();
      size_t written = 0;
      size_t totalWritten = 0;
      uint8_t buff[128];
      unsigned long lastProgress = millis();

      // Stream data with progress tracking and timeout protection
      while (http.connected() && (written < (size_t)contentLength)) {
        size_t available = stream->available();
        if (available) {
          int bytesToRead = ((available > sizeof(buff)) ? sizeof(buff) : available);
          int bytesRead = stream->readBytes(buff, bytesToRead);
          
          size_t bytesWritten = Update.write(buff, bytesRead);
          if (bytesWritten != (size_t)bytesRead) {
            handleUpdateFailure("Write operation failed");
            Update.abort();
            http.end();
            retryCount++;
            break;
          }
          
          written += bytesRead;
          totalWritten += bytesRead;
          lastProgress = millis();

          // Print progress every 10%
          static int lastPercent = 0;
          int percent = (totalWritten * 100) / contentLength;
          if (percent >= lastPercent + 10) {
            Serial.printf("Progress: %d%%\n", percent);
            lastPercent = percent;
          }
        } else {
          delay(10);
        }

        // Check for timeout during download
        if (millis() - lastProgress > HTTP_TIMEOUT) {
          handleUpdateFailure("Download timeout");
          Update.abort();
          http.end();
          retryCount++;
          break;
        }

        // Check WiFi connection during update
        if (WiFi.status() != WL_CONNECTED) {
          handleUpdateFailure("WiFi disconnected during update");
          Update.abort();
          http.end();
          retryCount++;
          break;
        }
      }

      if (written == (size_t)contentLength)
      {
        Serial.println("\nDownload complete, finalizing update...");
        
        if (Update.end(true)) // true = set the size to the current progress
        {
          if (Update.isFinished()) {
            Serial.println("✓ OTA update completed successfully!");
            saveUpdateState(STATE_SUCCESS);
            updateSuccess = true;
            http.end();
            delay(1000);
            Serial.println("Rebooting in 3 seconds...");
            delay(3000);
            ESP.restart();
          } else {
            handleUpdateFailure("Update not finished");
            Update.printError(Serial);
          }
        }
        else
        {
          handleUpdateFailure("Update.end() failed");
          Update.printError(Serial);
        }
      }
      else
      {
        char errorMsg[64];
        snprintf(errorMsg, sizeof(errorMsg), "Download incomplete: %d/%d bytes", written, contentLength);
        handleUpdateFailure(errorMsg);
        Update.printError(Serial);
      }
    }
    else
    {
      char errorMsg[128];
      snprintf(errorMsg, sizeof(errorMsg), "HTTP GET failed, code: %d", httpCode);
      handleUpdateFailure(errorMsg);
      Serial.printf("Error: %s\n", http.errorToString(httpCode).c_str());
      
      // Don't retry for certain HTTP errors
      if (httpCode == HTTP_CODE_NOT_FOUND || httpCode == HTTP_CODE_FORBIDDEN) {
        retryCount = MAX_RETRY_ATTEMPTS; // Stop retrying
      }
    }

    http.end();
    retryCount++;
  }

  if (!updateSuccess) {
    Serial.println("✗ OTA update failed after all retry attempts");
    saveUpdateState(STATE_FAILED);
  }
}

// Connect to WiFi with timeout protection
bool connectWiFi(unsigned long timeout) {
  Serial.print("Connecting to WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  
  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < timeout) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected! IP: ");
    Serial.println(WiFi.localIP());
    return true;
  }
  
  Serial.println("Connection failed!");
  return false;
}

// Save update state to persistent storage
void saveUpdateState(UpdateState state) {
  preferences.putUInt("state", (uint32_t)state);
}

// Get update state from persistent storage
UpdateState getUpdateState() {
  return (UpdateState)preferences.getUInt("state", STATE_IDLE);
}

// Increment boot counter
void incrementBootCount() {
  int count = preferences.getInt("bootCount", 0);
  preferences.putInt("bootCount", count + 1);
}

// Get boot count
int getBootCount() {
  return preferences.getInt("bootCount", 0);
}

// Reset boot counter
void resetBootCount() {
  preferences.putInt("bootCount", 0);
}

// Handle update failure with logging
void handleUpdateFailure(const char* reason) {
  Serial.printf("✗ Update failed: %s\n", reason);
  saveUpdateState(STATE_FAILED);
}
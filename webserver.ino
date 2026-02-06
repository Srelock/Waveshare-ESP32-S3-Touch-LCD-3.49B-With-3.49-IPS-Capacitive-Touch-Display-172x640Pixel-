#include "esp_vfs_fat.h"
#include "sdcard_bsp.h"
#include <WebServer.h>
#include <WiFi.h>

// Display Includes
#include "i2c_bsp.h"
#include "lvgl_port.h"
#include "secrets.h"
#include "src/lcd_bl_bsp/lcd_bl_pwm_bsp.h"
#include "user_config.h"


// WiFi Credentials
const char *ssid = SECRET_SSID;
const char *password = SECRET_WIFI_PASS;

// Webserver Credentials
const char *www_username = SECRET_WWW_USER;
const char *www_password = SECRET_WWW_PASS;

// WebServer instance on port 80
WebServer server(80);

#include <dirent.h>

FILE *uploadFile = NULL;

void handleFileUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    String filename = upload.filename;
    if (!filename.startsWith("/"))
      filename = "/" + filename;
    String path = "/sdcard" + filename;
    Serial.printf("handleFileUpload Name: %s\n", path.c_str());
    uploadFile = fopen(path.c_str(), "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) {
      fwrite(upload.buf, 1, upload.currentSize, uploadFile);
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) {
      fclose(uploadFile);
      uploadFile = NULL;
      Serial.printf("handleFileUpload Size: %u\n", upload.totalSize);
    }
  }
}

// Helper to determine MIME type
String getContentType(String filename) {
  if (filename.endsWith(".html"))
    return "text/html";
  else if (filename.endsWith(".css"))
    return "text/css";
  else if (filename.endsWith(".js"))
    return "application/javascript";
  else if (filename.endsWith(".png"))
    return "image/png";
  else if (filename.endsWith(".jpg"))
    return "image/jpeg";
  else if (filename.endsWith(".gif"))
    return "image/gif";
  else if (filename.endsWith(".ico"))
    return "image/x-icon";
  return "text/plain";
}

// Function to stream files from SD card
bool handleFileRead(String path) {
  Serial.printf("handleFileRead: %s\n", path.c_str());
  if (path == "/")
    path = "/index.html";

  String contentType = getContentType(path);
  String fullPath = "/sdcard" + path;

  FILE *f = fopen(fullPath.c_str(), "r");
  if (f == NULL)
    return false;

  // Get file size
  fseek(f, 0, SEEK_END);
  size_t fileSize = ftell(f);
  fseek(f, 0, SEEK_SET);

  // Manually send headers to ensure correct Content-Length
  String header = "HTTP/1.1 200 OK\r\n";
  header += "Content-Type: " + contentType + "\r\n";
  header += "Content-Length: " + String(fileSize) + "\r\n";
  header += "Connection: close\r\n\r\n";
  server.client().write(header.c_str(), header.length());

  // Stream file in chunks
  uint8_t buf[1024];
  size_t readBytes;
  while ((readBytes = fread(buf, 1, sizeof(buf), f)) > 0) {
    server.client().write(buf, readBytes);
  }

  fclose(f);
  return true;
}

// Function to handle file deletion
void handleDelete() {
  if (!server.authenticate(www_username, www_password)) {
    return server.requestAuthentication();
  }
  if (server.hasArg("file")) {
    String path = server.arg("file");
    if (path != "/" && path != "/sdcard") { // Simple protection
      Serial.printf("Deleting: %s\n", path.c_str());
      remove(path.c_str());
    }
  }
  // Redirect back to /setup after deleting
  server.sendHeader("Location", "/setup", true);
  server.send(302, "text/plain", "");
}

// Dedicated Setup/Admin Page
void handleSetup() {
  if (!server.authenticate(www_username, www_password)) {
    return server.requestAuthentication();
  }
  String html = "<html><head><title>ESP32 Setup</title></head><body>";
  html += "<h1>SD Card Manager</h1>";
  html += "<p><a href='/'>Go to Home Page</a></p>";

  // List existing files
  html += "<h3>Current Files on SD Card:</h3><ul>";
  DIR *dir = opendir("/sdcard");
  if (dir) {
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
      String fname = String(ent->d_name);
      String fpath = "/sdcard/" + fname;
      html += "<li>" + fname + " <a href='/delete?file=" + fpath +
              "' onclick=\"return confirm('Delete " + fname +
              "?');\">[Delete]</a></li>";
    }
    closedir(dir);
  } else {
    html += "<li>(Could not list files)</li>";
  }
  html += "</ul>";

  html += "<h3>Upload New File</h3>";
  html += "<form method='POST' action='/upload' enctype='multipart/form-data'>";
  html += "<input type='file' name='file'><br><br>";
  html += "<input type='submit' value='Upload File'>";
  html += "</form></body></html>";
  server.send(200, "text/html", html);
}

void handleRoot() {
  if (!server.authenticate(www_username, www_password)) {
    return server.requestAuthentication();
  }

  if (!handleFileRead("/")) {
    // If index.html is missing, go to setup
    handleSetup();
  }
}

void handleStatus() {
  if (!server.authenticate(www_username, www_password)) {
    return server.requestAuthentication();
  }
  String json = "{";
  json += "\"uptime\":" + String(millis());
  json += ", \"heap_free\":" + String(ESP.getFreeHeap());
  json += "}";
  server.send(200, "application/json", json);
}

void handleNotFound() {
  if (!server.authenticate(www_username, www_password)) {
    return server.requestAuthentication();
  }

  // Try to serve the requested file from SD Card
  if (handleFileRead(server.uri())) {
    return;
  }

  String message = "File Not Found\n\n";
  message += "URI: ";
  message += server.uri();
  message += "\nMethod: ";
  message += (server.method() == HTTP_GET) ? "GET" : "POST";
  server.send(404, "text/plain", message);
}

void setup() {
  // Init I2C
  i2c_master_Init();

  Serial.begin(115200);
  delay(1000);

  // Init LVGL & Display
  Serial.println("Initializing Display...");
  lvgl_port_init();
  lcd_bl_pwm_bsp_init(LCD_PWM_MODE_255); // Turn on backlight

  Serial.println("\nStarting Webserver...");

  // Initialize SD Card
  Serial.println("Initializing SD Card...");
  sdcard_init();

  // Connect to WiFi
  ui_update_status("Connecting...", "WiFi");

  Serial.print("Connecting to ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 20) {
    delay(500);
    Serial.print(".");
    retry++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("");
    Serial.println("WiFi connected");
    Serial.println("IP address: ");
    Serial.println(WiFi.localIP());
    ui_update_status(WiFi.localIP().toString().c_str(), "Running");
  } else {
    Serial.println("\nWiFi connection failed!");
    ui_update_status("Failed", "WiFi Error");
  }

  // Setup Web Server Routes
  server.on("/", handleRoot);
  server.on("/setup", handleSetup); // Dedicated setup page
  server.on("/status", handleStatus);
  server.on("/delete", handleDelete); // Add delete route
  // Upload Handler
  server.on(
      "/upload", HTTP_POST,
      []() {
        if (!server.authenticate(www_username, www_password)) {
          return server.requestAuthentication();
        }
        server.send(
            200, "text/plain",
            "Upload successful! <a href='/setup'>Go Back to Manager</a>");
      },
      handleFileUpload);

  server.onNotFound(handleNotFound);

  server.begin();
  Serial.println("HTTP server started");
}

void loop() { server.handleClient(); }

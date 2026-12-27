#pragma once

#include <HalStorage.h>
#include <WebServer.h>

#include <string_view>

#include "ChunkedResponse.h"

class WebDAVHandler : public RequestHandler {
 public:
  // RequestHandler interface
  bool canHandle(WebServer& server, HTTPMethod method, const String& uri) override;
  bool canRaw(WebServer& server, const String& uri) override;
  void raw(WebServer& server, const String& uri, HTTPRaw& raw) override;
  bool handle(WebServer& server, HTTPMethod method, const String& uri) override;

 private:
  // PUT streaming state (raw() is called in chunks)
  FsFile _putFile;
  String _putPath;
  bool _putOk = false;
  bool _putExisted = false;
  bool _putChunked = false;              // the body is still on the connection, in chunks
  bool _putEncodingUnsupported = false;  // it cannot be read at all

  // WebDAV method handlers
  void handleOptions(WebServer& s);
  void handlePropfind(WebServer& s);
  void handleGet(WebServer& s);
  void handleHead(WebServer& s);
  void handlePut(WebServer& s);
  void writePut(const HTTPRaw& raw);
  bool receiveChunkedPut(NetworkClient& client, HTTPRaw& raw);
  void handleDelete(WebServer& s);
  void handleMkcol(WebServer& s);
  void handleMove(WebServer& s);
  void handleCopy(WebServer& s);
  void handleLock(WebServer& s);
  void handleUnlock(WebServer& s);

  // Utilities
  String getRequestPath(WebServer& s) const;
  String getDestinationPath(WebServer& s) const;
  bool isProtectedPath(const String& path) const;
  int getDepth(WebServer& s) const;
  bool getOverwrite(WebServer& s) const;
  // `path` is a path, or the folder of `name`.
  void sendPropEntry(ChunkedResponse& out, const char* path, const char* name, bool isDir, size_t size) const;
  const char* getMimeType(std::string_view path) const;
};

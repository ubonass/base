#include <iostream>

#include "App.h"

struct UserData {
  int something;
};

int main() {
  uWS::App app;
  uWS::App::WebSocketBehavior<UserData> behavior;
  behavior.open = [](auto* ws) { ws->subscribe("oh_interesting_subject"); };
  behavior.message = [](auto* ws, std::string_view message,
                        uWS::OpCode opCode) { ws->send(message, opCode); };

  app.ws<UserData>("/*", std::move(behavior))
      .listen(9001,
              [](auto* listenSocket) {
                if (listenSocket) {
                  std::cout << "Listening on port " << 9001 << std::endl;
                } else {
                  std::cout << "Failed to load certs or to bind to port"
                            << std::endl;
                }
              })
      .run();

  return 0;
}

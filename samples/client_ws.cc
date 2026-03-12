#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXUserAgent.h>
#include <ixwebsocket/IXWebSocket.h>

#include <iostream>


int main() {
#if defined(_WIN32)
  // Required on Windows
  ix::initNetSystem();
#endif

  ix::WebSocket ws;
  ws.setUrl("ws://localhost:9001");

  ws.setOnMessageCallback([](const ix::WebSocketMessagePtr& msg) {
    if (msg->type == ix::WebSocketMessageType::Open) {
      std::cout << "Connected to server" << std::endl;
      // 连接成功后发送一条消息
    } else if (msg->type == ix::WebSocketMessageType::Message) {
      std::cout << "Received: " << msg->str << std::endl;
    } else if (msg->type == ix::WebSocketMessageType::Close) {
      std::cout << "Connection closed" << std::endl;
    } else if (msg->type == ix::WebSocketMessageType::Error) {
      std::cerr << "Error: " << msg->errorInfo.reason << std::endl;
    }
  });

  ws.start();
  // ws.waitForOpen();
  ws.send("Hello from client");

  // 等待用户输入后退出
  // Display a prompt
  std::cout << "> " << std::flush;

  std::string text;
  // Read text from the console and send messages in text mode.
  // Exit with Ctrl-D on Unix or Ctrl-Z on Windows.
  while (std::getline(std::cin, text)) {
    ws.send(text);
    std::cout << "> " << std::flush;
  }

  return 0;
}

//
// Created by serna on 1/21/2026.
//

#include <iostream>
#include <thread>
#include <string>
#include <cstring>
#include <mutex>
#include <vector>
#include <SDL3/SDL.h>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
    #define SOCKET int
    #define INVALID_SOCKET -1
    #define SOCKET_ERROR -1
    #define closesocket close
#endif

const int BUFFER_SIZE = 1024;
const int DISCOVERY_PORT = 8081;

struct ServerInfo {
    std::string name;
    std::string ip;
    int port;
};

struct Message {
    std::string text;
    bool isServer;
};

std::vector<Message> messages;
std::mutex messagesMutex;

std::vector<ServerInfo> discoverServers() {
    std::vector<ServerInfo> servers;

    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) return servers;

    int broadcast = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (char*)&broadcast, sizeof(broadcast));

#ifdef _WIN32
    DWORD timeout = 2000;
#else
    struct timeval timeout;
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;
#endif
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));

    sockaddr_in broadcastAddr{};
    broadcastAddr.sin_family = AF_INET;
    broadcastAddr.sin_port = htons(DISCOVERY_PORT);
    broadcastAddr.sin_addr.s_addr = INADDR_BROADCAST;

    const char* message = "DISCOVER_SERVER";
    sendto(sock, message, strlen(message), 0,
           (sockaddr*)&broadcastAddr, sizeof(broadcastAddr));

    char buffer[256];
    sockaddr_in serverAddr{};
    socklen_t serverLen = sizeof(serverAddr);

    while (true) {
        int n = recvfrom(sock, buffer, sizeof(buffer) - 1, 0,
                        (sockaddr*)&serverAddr, &serverLen);
        if (n <= 0) break;

        buffer[n] = '\0';
        std::string response(buffer);

        if (response.find("GAME_SERVER:") == 0) {
            ServerInfo info;
            size_t pos1 = response.find(':');
            size_t pos2 = response.find(':', pos1 + 1);

            info.name = response.substr(pos1 + 1, pos2 - pos1 - 1);
            info.ip = inet_ntoa(serverAddr.sin_addr);
            info.port = std::stoi(response.substr(pos2 + 1));

            servers.push_back(info);
        }
    }

    closesocket(sock);
    return servers;
}

void addMessage(const std::string& msg, bool isServer) {
    std::lock_guard lock(messagesMutex);
    messages.push_back({msg, isServer});
    if (messages.size() > 50) {
        messages.erase(messages.begin());
    }
}

void receiveMessages(SOCKET sock, bool& connected) {
    char buffer[BUFFER_SIZE];
    while (connected) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytesReceived = recv(sock, buffer, BUFFER_SIZE - 1, 0);

        if (bytesReceived <= 0) {
            addMessage("Disconnected from server", true);
            connected = false;
            break;
        }

        std::string msg(buffer);
        msg.erase(msg.find_last_not_of("\n\r") + 1);
        addMessage(msg, false);
    }
}

void renderText(SDL_Renderer* renderer, const std::string& text, int x, int y, SDL_Color color, float scale = 2.0f) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    // Render text with scaling - each character is drawn larger
    for (size_t i = 0; i < text.length(); i++) {
        SDL_RenderDebugText(renderer, x + (i * 8), y , std::string(1, text[i]).c_str());
    }
}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow("Game Client", 1000, 700, SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);

    // Set window icon (simple 16x16 client icon pattern)
    SDL_Surface* icon = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBA32);
    if (icon) {
        uint32_t* pixels = (uint32_t*)icon->pixels;
        for (int i = 0; i < 16 * 16; i++) {
            // Create a simple monitor/client pattern
            int x = i % 16;
            int y = i / 16;
            if ((x >= 2 && x <= 13 && y >= 2 && y <= 10) || (y >= 12 && y <= 13 && x >= 6 && x <= 9)) {
                pixels[i] = 0xFF0099FF; // Blue
            } else {
                pixels[i] = 0xFF333333; // Dark grey
            }
        }
        SDL_SetWindowIcon(window, icon);
        SDL_DestroySurface(icon);
    }

    enum class State { DISCOVERING, SERVER_LIST, CONNECTED };
    State currentState = State::DISCOVERING;

    std::vector<ServerInfo> servers;
    int selectedServer = -1;
    SOCKET clientSocket = INVALID_SOCKET;
    bool connected = false;
    std::string myUuid;
    std::string inputText;

    bool running = true;
    SDL_Event e;
    int windowWidth = 1000;
    int windowHeight = 700;

    addMessage("Press SPACE to discover servers", true);

    // Start text input for typing
    SDL_StartTextInput(window);

    while (running) {
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (e.type == SDL_EVENT_WINDOW_RESIZED) {
                windowWidth = e.window.data1;
                windowHeight = e.window.data2;
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && currentState == State::SERVER_LIST) {
                // Handle clicking on server boxes
                int mouseX = (int)e.button.x;
                int mouseY = (int)e.button.y;

                int y = 100;
                for (size_t i = 0; i < servers.size(); i++) {
                    if (mouseX >= 20 && mouseX <= 980 && mouseY >= y && mouseY <= y + 50) {
                        selectedServer = i;

                        // Double click to connect
                        if (e.button.clicks == 2) {
                            clientSocket = socket(AF_INET, SOCK_STREAM, 0);
                            sockaddr_in serverAddr{};
                            serverAddr.sin_family = AF_INET;
                            serverAddr.sin_port = htons(servers[selectedServer].port);
                            inet_pton(AF_INET, servers[selectedServer].ip.c_str(), &serverAddr.sin_addr);

                            if (connect(clientSocket, (sockaddr*)&serverAddr, sizeof(serverAddr)) == 0) {
                                connected = true;
                                currentState = State::CONNECTED;

                                char buffer[BUFFER_SIZE];
                                recv(clientSocket, buffer, BUFFER_SIZE - 1, 0);
                                std::string welcome(buffer);
                                if (welcome.find("UUID:") == 0) {
                                    myUuid = welcome.substr(5);
                                    myUuid.erase(myUuid.find_last_not_of("\n\r") + 1);
                                    addMessage("Connected! Your UUID: " + myUuid, true);
                                }

                                std::thread(receiveMessages, clientSocket, std::ref(connected)).detach();
                            } else {
                                addMessage("Connection failed", true);
                                closesocket(clientSocket);
                            }
                        }
                        break;
                    }
                    y += 60;
                }
            } else if (e.type == SDL_EVENT_KEY_DOWN) {
                if (currentState == State::DISCOVERING && e.key.key == SDLK_SPACE) {
                    addMessage("Discovering servers...", true);
                    servers = discoverServers();
                    addMessage("Found " + std::to_string(servers.size()) + " server(s)", true);
                    currentState = State::SERVER_LIST;
                } else if (currentState == State::SERVER_LIST) {
                    if (e.key.key == SDLK_1 && servers.size() > 0) {
                        selectedServer = 0;
                    } else if (e.key.key == SDLK_2 && servers.size() > 1) {
                        selectedServer = 1;
                    } else if (e.key.key == SDLK_3 && servers.size() > 2) {
                        selectedServer = 2;
                    } else if (e.key.key == SDLK_RETURN && selectedServer >= 0) {
                        clientSocket = socket(AF_INET, SOCK_STREAM, 0);
                        sockaddr_in serverAddr{};
                        serverAddr.sin_family = AF_INET;
                        serverAddr.sin_port = htons(servers[selectedServer].port);
                        inet_pton(AF_INET, servers[selectedServer].ip.c_str(), &serverAddr.sin_addr);

                        if (connect(clientSocket, (sockaddr*)&serverAddr, sizeof(serverAddr)) == 0) {
                            connected = true;
                            currentState = State::CONNECTED;

                            char buffer[BUFFER_SIZE];
                            recv(clientSocket, buffer, BUFFER_SIZE - 1, 0);
                            std::string welcome(buffer);
                            if (welcome.find("UUID:") == 0) {
                                myUuid = welcome.substr(5);
                                myUuid.erase(myUuid.find_last_not_of("\n\r") + 1);
                                addMessage("Connected! Your UUID: " + myUuid, true);
                            }

                            std::thread(receiveMessages, clientSocket, std::ref(connected)).detach();
                        } else {
                            addMessage("Connection failed", true);
                            closesocket(clientSocket);
                        }
                    } else if (e.key.key == SDLK_ESCAPE) {
                        currentState = State::DISCOVERING;
                        servers.clear();
                        selectedServer = -1;
                    }
                } else if (currentState == State::CONNECTED) {
                    if (e.key.key == SDLK_RETURN && !inputText.empty()) {
                        std::string msg = inputText + "\n";
                        send(clientSocket, msg.c_str(), msg.length(), 0);
                        addMessage("You: " + inputText, false);
                        inputText.clear();
                    } else if (e.key.key == SDLK_BACKSPACE && !inputText.empty()) {
                        inputText.pop_back();
                    }
                }
            } else if (e.type == SDL_EVENT_TEXT_INPUT && currentState == State::CONNECTED) {
                inputText += e.text.text;
            }
        }

        // Dark grey background
        SDL_SetRenderDrawColor(renderer, 45, 45, 45, 255);
        SDL_RenderClear(renderer);

        // Header
        SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
        SDL_FRect headerRect = {0, 0, 1000, 50};
        SDL_RenderFillRect(renderer, &headerRect);

        if (currentState == State::DISCOVERING) {
            renderText(renderer, "GAME CLIENT - Discovery Mode", 20, 15, {200, 200, 200, 255});

            int y = 100;
            std::lock_guard<std::mutex> lock(messagesMutex);
            for (const auto& msg : messages) {
                SDL_Color color = msg.isServer ? SDL_Color{150, 255, 150, 255} : SDL_Color{150, 200, 255, 255};
                renderText(renderer, msg.text, 20, y, color);
                y += 25;
            }

        } else if (currentState == State::SERVER_LIST) {
            renderText(renderer, "GAME CLIENT - Select Server (1-3, ENTER to connect, ESC to go back)", 20, 15, {200, 200, 200, 255});

            int y = 100;
            for (size_t i = 0; i < servers.size(); i++) {
                if (i == selectedServer) {
                    SDL_SetRenderDrawColor(renderer, 80, 120, 80, 255);
                } else {
                    SDL_SetRenderDrawColor(renderer, 60, 80, 60, 255);
                }
                SDL_FRect rect = {20, (float)y, 960, 50};
                SDL_RenderFillRect(renderer, &rect);

                std::string serverText = std::to_string(i + 1) + ". " + servers[i].name +
                                        " (" + servers[i].ip + ":" + std::to_string(servers[i].port) + ")";
                SDL_Color textColor = (i == selectedServer) ? SDL_Color{200, 255, 200, 255} : SDL_Color{150, 200, 150, 255};
                renderText(renderer, serverText, 30, y + 15, textColor);
                y += 60;
            }

        } else if (currentState == State::CONNECTED) {
            renderText(renderer, "GAME CLIENT - Connected", 20, 15, {200, 200, 200, 255});

            // Message area
            int y = 70;
            {
                std::lock_guard<std::mutex> lock(messagesMutex);
                int msgCount = 0;
                for (auto it = messages.rbegin(); it != messages.rend() && msgCount < 20; ++it) {
                    SDL_Color color = it->isServer ? SDL_Color{150, 255, 150, 255} : SDL_Color{150, 200, 255, 255};
                    renderText(renderer, it->text, 20, y, color);
                    y += 25;
                    msgCount++;
                }
            }

            // Input box
            SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
            SDL_FRect inputRect = {10, 620, 980, 40};
            SDL_RenderFillRect(renderer, &inputRect);

            std::string displayText = "> " + inputText;
            renderText(renderer, displayText, 20, 630, {200, 200, 200, 255});
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    if (connected) {
        closesocket(clientSocket);
    }

    SDL_StopTextInput(window);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

#ifdef _WIN32
    WSACleanup();
#endif

    return 0;
}
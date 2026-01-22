//
// Created by serna on 1/21/2026.
//
#include <iostream>
#include <vector>
#include <thread>
#include <mutex>
#include <cstring>
#include <sstream>
#include <random>
#include <iomanip>
#include <SDL3/SDL.h>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
    typedef int socklen_t;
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

const int GAME_PORT = 8080;
const int DISCOVERY_PORT = 8081;
const int BUFFER_SIZE = 1024;

enum class EventType {
    SERVER_STARTED,
    CLIENT_JOINED,
    CLIENT_LEFT,
    MESSAGE_RECEIVED
};

struct GameEvent {
    EventType type;
    std::string clientUuid;
    std::string message;
    uint64_t timestamp;
};

struct Client {
    SOCKET socket;
    std::string uuid;
    std::string name;
};

std::vector<Client> clients;
std::vector<GameEvent> events;
std::mutex clientsMutex;
std::mutex eventsMutex;
bool serverRunning = true;

std::string generateUUID() {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dis;

    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    ss << std::setw(8) << (dis(gen) & 0xFFFFFFFF) << "-";
    ss << std::setw(4) << (dis(gen) & 0xFFFF) << "-";
    ss << std::setw(4) << ((dis(gen) & 0x0FFF) | 0x4000) << "-";
    ss << std::setw(4) << ((dis(gen) & 0x3FFF) | 0x8000) << "-";
    ss << std::setw(12) << (dis(gen) & 0xFFFFFFFFFFFF);

    return ss.str();
}

void addEvent(EventType type, const std::string& uuid, const std::string& msg = "") {
    std::lock_guard<std::mutex> lock(eventsMutex);
    GameEvent evt;
    evt.type = type;
    evt.clientUuid = uuid;
    evt.message = msg;
    evt.timestamp = SDL_GetTicks();
    events.push_back(evt);

    if (events.size() > 100) {
        events.erase(events.begin());
    }
}

void broadcastMessage(const std::string& message, const std::string& senderUuid) {
    std::lock_guard<std::mutex> lock(clientsMutex);
    for (const auto& client : clients) {
        if (client.uuid != senderUuid) {
            send(client.socket, message.c_str(), message.length(), 0);
        }
    }
}

void discoveryListener() {
    SOCKET discSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (discSocket == INVALID_SOCKET) return;

    int opt = 1;
    setsockopt(discSocket, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(DISCOVERY_PORT);

    if (bind(discSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(discSocket);
        return;
    }

    std::cout << "Discovery service listening on port " << DISCOVERY_PORT << "\n";

    while (serverRunning) {
        char buffer[256];
        sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);

        int n = recvfrom(discSocket, buffer, sizeof(buffer), 0, (sockaddr*)&clientAddr, &clientLen);
        if (n > 0) {
            buffer[n] = '\0';
            if (strcmp(buffer, "DISCOVER_SERVER") == 0) {
                std::string response = "GAME_SERVER:GameServer:" + std::to_string(GAME_PORT);
                sendto(discSocket, response.c_str(), response.length(), 0,
                       (sockaddr*)&clientAddr, clientLen);
            }
        }
    }

    closesocket(discSocket);
}

void handleClient(Client client) {
    std::cout << "Client " << client.uuid << " connected\n";
    addEvent(EventType::CLIENT_JOINED, client.uuid);

    char buffer[BUFFER_SIZE];
    while (serverRunning) {
        memset(buffer, 0, BUFFER_SIZE);
        int bytesReceived = recv(client.socket, buffer, BUFFER_SIZE - 1, 0);

        if (bytesReceived <= 0) {
            break;
        }

        std::string message(buffer, bytesReceived);
        message.erase(message.find_last_not_of("\n\r") + 1);
        addEvent(EventType::MESSAGE_RECEIVED, client.uuid, message);

        std::string broadcastMsg = client.uuid + ": " + message;
        broadcastMessage(broadcastMsg, client.uuid);
    }

    std::cout << "Client " << client.uuid << " disconnected\n";
    addEvent(EventType::CLIENT_LEFT, client.uuid);

    {
        std::lock_guard<std::mutex> lock(clientsMutex);
        clients.erase(
            std::remove_if(clients.begin(), clients.end(),
                [&client](const Client& c) { return c.uuid == client.uuid; }),
            clients.end()
        );
    }

    closesocket(client.socket);
}

void acceptClients(SOCKET serverSocket) {
    while (serverRunning) {
        sockaddr_in clientAddr{};
        socklen_t clientAddrSize = sizeof(clientAddr);
        SOCKET clientSocket = accept(serverSocket, (sockaddr*)&clientAddr, &clientAddrSize);

        if (clientSocket == INVALID_SOCKET) continue;

        Client newClient;
        newClient.socket = clientSocket;
        newClient.uuid = generateUUID();
        newClient.name = "Player";

        std::string welcomeMsg = "UUID:" + newClient.uuid + "\n";
        send(clientSocket, welcomeMsg.c_str(), welcomeMsg.length(), 0);

        {
            std::lock_guard<std::mutex> lock(clientsMutex);
            clients.push_back(newClient);
        }

        std::thread(handleClient, newClient).detach();
    }
}

void renderText(SDL_Renderer* renderer, const std::string& text, int x, int y, SDL_Color color, float scale = 2.0f) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    // Render text with scaling - each character is drawn larger
    for (size_t i = 0; i < text.length(); i++) {
        SDL_RenderDebugText(renderer, x + (i * 8) , y, std::string(1, text[i]).c_str());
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

    SDL_Window* window = SDL_CreateWindow("Game Server - Port 8080", 1000, 700, SDL_WINDOW_RESIZABLE);
    if (!window) {
        std::cerr << "Window creation failed: " << SDL_GetError() << "\n";
        return 1;
    }

    // Set window icon (simple 16x16 server icon pattern)
    SDL_Surface* icon = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBA32);
    if (icon) {
        uint32_t* pixels = (uint32_t*)icon->pixels;
        for (int i = 0; i < 16 * 16; i++) {
            // Create a simple server rack pattern
            int x = i % 16;
            int y = i / 16;
            if ((y >= 2 && y <= 4) || (y >= 7 && y <= 9) || (y >= 12 && y <= 14)) {
                pixels[i] = 0xFF00FF00; // Green
            } else {
                pixels[i] = 0xFF333333; // Dark grey
            }
        }
        SDL_SetWindowIcon(window, icon);
        SDL_DestroySurface(icon);
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::cerr << "Renderer creation failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SOCKET serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = INADDR_ANY;
    serverAddr.sin_port = htons(GAME_PORT);

    bind(serverSocket, (sockaddr*)&serverAddr, sizeof(serverAddr));
    listen(serverSocket, SOMAXCONN);

    std::cout << "Server running on port " << GAME_PORT << "\n";
    addEvent(EventType::SERVER_STARTED, "SERVER", "Server started on port " + std::to_string(GAME_PORT));

    std::thread discoveryThread(discoveryListener);
    discoveryThread.detach();

    std::thread acceptThread(acceptClients, serverSocket);
    acceptThread.detach();

    bool running = true;
    SDL_Event e;

    while (running) {
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) {
                running = false;
            }
        }

        // Dark grey background
        SDL_SetRenderDrawColor(renderer, 45, 45, 45, 255);
        SDL_RenderClear(renderer);

        // Header
        SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
        SDL_FRect headerRect = {0, 0, 1000, 50};
        SDL_RenderFillRect(renderer, &headerRect);

        renderText(renderer, "GAME SERVER - Connected Clients", 20, 15, {200, 200, 200, 255});

        // Connected clients section
        int y = 70;
        {
            std::lock_guard<std::mutex> lock(clientsMutex);

            if (clients.empty()) {
                renderText(renderer, "No clients connected", 20, y, {150, 150, 150, 255});
            } else {
                for (const auto& client : clients) {
                    SDL_SetRenderDrawColor(renderer, 60, 80, 60, 255);
                    SDL_FRect clientRect = {10, (float)y, 980, 30};
                    SDL_RenderFillRect(renderer, &clientRect);

                    std::string clientInfo = "UUID: " + client.uuid;
                    renderText(renderer, clientInfo, 20, y + 8, {150, 255, 150, 255});

                    y += 40;
                }
            }
        }

        // Event log section
        y += 20;
        SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
        SDL_FRect logHeaderRect = {0, (float)y, 1000, 40};
        SDL_RenderFillRect(renderer, &logHeaderRect);
        renderText(renderer, "EVENT LOG", 20, y + 10, {200, 200, 200, 255});

        y += 50;
        int logY = y;

        {
            std::lock_guard<std::mutex> lock(eventsMutex);

            // Show most recent events (reversed)
            int eventsShown = 0;
            for (auto it = events.rbegin(); it != events.rend() && eventsShown < 10; ++it) {
                std::string eventText;
                SDL_Color textColor;

                if (it->type == EventType::SERVER_STARTED) {
                    eventText = "[SERVER] " + it->message;
                    textColor = {150, 255, 150, 255}; // Light green
                } else if (it->type == EventType::CLIENT_JOINED) {
                    eventText = "[SERVER] Client joined: " + it->clientUuid;
                    textColor = {150, 255, 150, 255}; // Light green
                } else if (it->type == EventType::CLIENT_LEFT) {
                    eventText = "[SERVER] Client left: " + it->clientUuid;
                    textColor = {150, 255, 150, 255}; // Light green
                } else if (it->type == EventType::MESSAGE_RECEIVED) {
                    eventText = "[" + it->clientUuid.substr(0, 8) + "...] " + it->message;
                    textColor = {150, 200, 255, 255}; // Light blue
                }

                renderText(renderer, eventText, 20, logY, textColor);
                logY += 25;
                eventsShown++;
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    serverRunning = false;
    closesocket(serverSocket);

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

#ifdef _WIN32
    WSACleanup();
#endif

    return 0;
}
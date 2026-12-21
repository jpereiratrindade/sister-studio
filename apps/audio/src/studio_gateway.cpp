#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

std::atomic_bool running{true};

void stop(int) {
    running = false;
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return value;
}

std::string header_value(const std::string& headers, const std::string& name) {
    const auto lowered = lower(headers);
    const auto prefix = lower(name) + ":";
    auto position = lowered.find("\r\n" + prefix);
    if (position == std::string::npos && lowered.rfind(prefix, 0) == 0) {
        position = 0;
    } else if (position != std::string::npos) {
        position += 2;
    }
    if (position == std::string::npos) {
        return {};
    }
    const auto start = headers.find(':', position) + 1;
    const auto end = headers.find("\r\n", start);
    auto value = headers.substr(start, end - start);
    value.erase(0, value.find_first_not_of(" \t"));
    return value;
}

struct Destination {
    int port;
    std::string path;
};

struct Identity {
    std::string user_id;
    std::string name;
    std::string role;
    std::string authority;
};

Destination route(const std::string& path, const std::string& headers) {
    const auto query = path.find('?');
    auto clean_path = path.substr(0, query);

    if (const char* base_path = std::getenv("SISTER_STUDIO_BASE_PATH")) {
        std::string prefix = base_path;
        if (!prefix.empty() && clean_path.starts_with(prefix)) {
            clean_path = clean_path.substr(prefix.size());
            if (clean_path.empty()) clean_path = "/";
        }
    }

    const auto referer = header_value(headers, "Referer");
    const bool from_voice = referer.find("/voz") != std::string::npos;
    const bool from_video = referer.find("/video") != std::string::npos;

    if (clean_path == "/voz" || clean_path.rfind("/voz/", 0) == 0) {
        auto upstream = path.size() <= 5 ? "/" : path.substr(4);
        return {18043, upstream};
    }
    if (clean_path.rfind("/video/", 0) == 0) {
        return {18014, path.substr(6)};
    }
    if (clean_path.rfind("/static/", 0) == 0 || clean_path == "/login" || clean_path == "/certificado-ca" ||
        clean_path.rfind("/admin/", 0) == 0 || clean_path.rfind("/voice/", 0) == 0 ||
        clean_path.rfind("/outputs/", 0) == 0 || clean_path == "/tts" ||
        clean_path.rfind("/api/auth/", 0) == 0 || clean_path == "/api/me" ||
        clean_path.rfind("/api/admin/", 0) == 0 || clean_path == "/api/voices" ||
        clean_path.rfind("/api/files", 0) == 0 ||
        clean_path == "/api/generate" || (clean_path == "/api/status" && from_voice)) {
        return {18043, path};
    }
    if (clean_path == "/video" || clean_path.rfind("/api/project", 0) == 0 ||
        clean_path == "/api/render" || clean_path.rfind("/api/audio/", 0) == 0 ||
        clean_path.rfind("/api/subtitles", 0) == 0 || clean_path.rfind("/api/image/", 0) == 0 ||
        clean_path.rfind("/api/scenes", 0) == 0 || (clean_path == "/api/status" && from_video)) {
        return {18014, path};
    }
    return {18013, path};
}

bool send_socket(int socket_fd, const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
        const auto count = send(socket_fd, data + sent, size - sent, MSG_NOSIGNAL);
        if (count <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }
    return true;
}

bool send_tls(SSL* ssl, const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
        const auto count = SSL_write(ssl, data + sent, static_cast<int>(std::min<std::size_t>(size - sent, 1 << 20)));
        if (count <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }
    return true;
}

void send_json(SSL* ssl, int status, std::string_view reason, const std::string& body) {
    const auto response = "HTTP/1.1 " + std::to_string(status) + " " + std::string(reason) +
                          "\r\nContent-Type: application/json; charset=utf-8\r\n"
                          "Cache-Control: no-store\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    send_tls(ssl, response.data(), response.size());
}

std::string read_secret(const std::string& path) {
    std::ifstream input(path);
    std::string secret;
    std::getline(input, secret);
    while (!secret.empty() && std::isspace(static_cast<unsigned char>(secret.back()))) {
        secret.pop_back();
    }
    return secret;
}

bool secure_equal(std::string_view left, std::string_view right) {
    return left.size() == right.size() &&
           CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
}

bool module_available(int port) {
    const int probe = socket(AF_INET, SOCK_STREAM, 0);
    if (probe < 0) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    const bool available = connect(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    close(probe);
    return available;
}

std::string utc_now() {
    const auto now = std::chrono::system_clock::now();
    const auto value = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&value, &utc);
    std::ostringstream output;
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return output.str();
}

std::string capabilities_json() {
    return R"json({"contract_id":"sister-studio.integration","contract_version":"1.0.0","system":{"id":"sister_studio","name":"Sister-Studio","version":"0.3.0-alpha.10"},"capabilities":[{"id":"composition","name":"Composição musical","inputs":["generation_parameters"],"outputs":["midi","wav","ogg"],"operation_data_class":"may_contain_personal_data"},{"id":"voice","name":"Síntese e clonagem de voz","inputs":["text","voice_sample"],"outputs":["wav","srt","voice_profile"],"operation_data_class":"high_risk_personal_data"},{"id":"video","name":"Composição de vídeo","inputs":["images","audio","subtitles","project_configuration"],"outputs":["mp4"],"operation_data_class":"may_contain_personal_data"}],"sharing":{"scope":"restricted","contains_personal_data":false,"contains_sensitive_data":false,"content_included":false}})json";
}

std::string health_json() {
    const bool composition = module_available(18013);
    const bool voice = module_available(18043);
    const bool video = module_available(18014);
    const auto state = [](bool available) { return available ? "available" : "offline"; };
    const auto status = composition && voice && video ? "ok" : "degraded";
    return "{\"contract_id\":\"sister-studio.integration\",\"contract_version\":\"1.0.0\","
           "\"status\":\"" +
           std::string(status) + "\",\"checked_at\":\"" + utc_now() +
           "\",\"modules\":[{\"id\":\"composition\",\"status\":\"" + state(composition) +
           "\"},{\"id\":\"voice\",\"status\":\"" + state(voice) +
           "\"},{\"id\":\"video\",\"status\":\"" + state(video) + "\"}]}";
}

bool handle_sister_integration(SSL* ssl, const std::string& method, const std::string& path,
                               const std::string& headers, const std::string& token) {
    const auto query = path.find('?');
    const auto clean_path = path.substr(0, query);
    if (clean_path != "/api/sister/v1/capabilities" && clean_path != "/api/sister/v1/health") {
        return false;
    }
    if (method != "GET") {
        send_json(ssl, 405, "Method Not Allowed", "{\"error\":\"method_not_allowed\"}");
        return true;
    }
    const auto authorization = header_value(headers, "Authorization");
    constexpr std::string_view bearer = "Bearer ";
    if (authorization.rfind(bearer, 0) != 0 ||
        !secure_equal(std::string_view(authorization).substr(bearer.size()), token)) {
        send_json(ssl, 401, "Unauthorized", "{\"error\":\"integration_authentication_required\"}");
        return true;
    }
    send_json(ssl, 200, "OK",
              clean_path.ends_with("/capabilities") ? capabilities_json() : health_json());
    return true;
}

bool public_path(const std::string& path) {
    const auto query = path.find('?');
    const auto clean_path = path.substr(0, query);
    return clean_path == "/login" || clean_path == "/certificado-ca" ||
           clean_path.rfind("/static/", 0) == 0 ||
           clean_path == "/api/auth/bootstrap" || clean_path == "/api/auth/register" ||
           clean_path == "/api/auth/login" || clean_path == "/api/health" ||
           clean_path.rfind("/api/modules/", 0) == 0;
}

bool api_path(const std::string& path) {
    const auto query = path.find('?');
    const auto clean_path = path.substr(0, query);
    return clean_path.rfind("/api/", 0) == 0 || clean_path.rfind("/voice/", 0) == 0 ||
           clean_path.rfind("/outputs/", 0) == 0 || clean_path == "/tts";
}

std::string json_field(const std::string& response, const std::string& field) {
    const std::regex pattern("\"" + field + R"re("\s*:\s*"((?:\\.|[^"\\])*)")re");
    std::smatch match;
    if (!std::regex_search(response, match, pattern)) {
        return {};
    }
    std::string value;
    bool escaped = false;
    for (const char character : match[1].str()) {
        if (escaped) {
            switch (character) {
                case 'n': value += '\n'; break;
                case 'r': value += '\r'; break;
                case 't': value += '\t'; break;
                default: value += character; break;
            }
            escaped = false;
        } else if (character == '\\') {
            escaped = true;
        } else {
            value += character;
        }
    }
    return value;
}

std::string json_escape(std::string_view value) {
    std::string escaped;
    for (const char character : value) {
        switch (character) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += character; break;
        }
    }
    return escaped;
}

std::optional<Identity> identity_from_service(int port, const std::string& cookie,
                                              const std::string& id_field,
                                              const std::string& authority) {
    const int identity = socket(AF_INET, SOCK_STREAM, 0);
    if (identity < 0) {
        return std::nullopt;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (connect(identity, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        close(identity);
        return std::nullopt;
    }
    const auto request = "GET /api/me HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                         "\r\nCookie: " + cookie +
                         "\r\nConnection: close\r\n\r\n";
    if (!send_socket(identity, request.data(), request.size())) {
        close(identity);
        return std::nullopt;
    }
    std::string response;
    char chunk[4096];
    while (true) {
        const auto count = recv(identity, chunk, sizeof(chunk), 0);
        if (count <= 0) {
            break;
        }
        response.append(chunk, static_cast<std::size_t>(count));
    }
    close(identity);
    if (response.rfind("HTTP/1.1 200", 0) != 0 && response.rfind("HTTP/1.0 200", 0) != 0) {
        return std::nullopt;
    }
    auto user_id = lower(json_field(response, id_field));
    if (!std::regex_match(
            user_id,
            std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"))) {
        return std::nullopt;
    }
    auto role = json_field(response, "role");
    if (role != "admin" && role != "user") {
        role = "user";
    }
    auto name = json_field(response, "name");
    if (name.empty() || name.size() > 160) {
        name = authority == "sister" ? "Usuário SisTer" : "Usuário Sister-Studio";
    }
    return Identity{std::move(user_id), std::move(name), std::move(role), authority};
}

std::optional<Identity> authenticated_user(const std::string& headers,
                                           const std::vector<int>& sister_ports) {
    const auto cookie = header_value(headers, "Cookie");
    if (cookie.empty()) {
        return std::nullopt;
    }
    if (auto local = identity_from_service(18043, cookie, "user_id", "sister_studio")) {
        return local;
    }
    for (const int port : sister_ports) {
        if (auto federated = identity_from_service(port, cookie, "id", "sister")) {
            return federated;
        }
    }
    return std::nullopt;
}

void require_login(SSL* ssl, bool api_request) {
    if (api_request) {
        const std::string body = "{\"detail\":\"Autenticação do Sister-Studio necessária.\"}";
        const auto response = "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json; charset=utf-8\r\n"
                              "Cache-Control: no-store\r\nContent-Length: " +
                              std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        send_tls(ssl, response.data(), response.size());
        return;
    }
    const std::string response = "HTTP/1.1 303 See Other\r\nLocation: /login\r\nCache-Control: no-store\r\n"
                                 "Content-Length: 0\r\nConnection: close\r\n\r\n";
    send_tls(ssl, response.data(), response.size());
}

void redirect_to(SSL* ssl, std::string_view location) {
    const std::string response =
        "HTTP/1.1 303 See Other\r\nLocation: " + std::string(location) +
        "\r\nCache-Control: no-store\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send_tls(ssl, response.data(), response.size());
}

void fail(SSL* ssl, int status, const std::string& message) {
    const auto body = "{\"error\":\"" + message + "\"}";
    const auto response = "HTTP/1.1 " + std::to_string(status) +
                          " Gateway Error\r\nContent-Type: application/json\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    send_tls(ssl, response.data(), response.size());
}

void handle_client(int client, SSL_CTX* context, const std::string& integration_token,
                   const std::vector<int>& sister_ports) {
    SSL* ssl = SSL_new(context);
    SSL_set_fd(ssl, client);
    if (SSL_accept(ssl) <= 0) {
        SSL_free(ssl);
        close(client);
        return;
    }

    std::string buffered;
    buffered.reserve(64 * 1024);
    char chunk[64 * 1024];
    std::size_t header_end = std::string::npos;
    while (buffered.size() < 1024 * 1024 && header_end == std::string::npos) {
        const auto count = SSL_read(ssl, chunk, sizeof(chunk));
        if (count <= 0) {
            break;
        }
        buffered.append(chunk, static_cast<std::size_t>(count));
        header_end = buffered.find("\r\n\r\n");
    }
    if (header_end == std::string::npos) {
        fail(ssl, 400, "invalid_request");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }

    const auto first_end = buffered.find("\r\n");
    const auto first_line = buffered.substr(0, first_end);
    const auto method_end = first_line.find(' ');
    const auto path_end = first_line.find(' ', method_end + 1);
    if (method_end == std::string::npos || path_end == std::string::npos) {
        fail(ssl, 400, "invalid_request_line");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    const auto method = first_line.substr(0, method_end);
    const auto path = first_line.substr(method_end + 1, path_end - method_end - 1);
    const auto headers = buffered.substr(first_end + 2, header_end - first_end - 2);
    if (handle_sister_integration(ssl, method, path, headers, integration_token)) {
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    const auto query = path.find('?');
    const auto clean_path = path.substr(0, query);
    const bool login_path = clean_path == "/login";
    const auto identity = (!public_path(path) || login_path)
        ? authenticated_user(headers, sister_ports)
        : std::optional<Identity>{};
    if (login_path && identity) {
        redirect_to(ssl, "/");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    if (!public_path(path) && !identity) {
        require_login(ssl, api_path(path));
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    if (clean_path == "/api/me" && identity && identity->authority == "sister") {
        send_json(
            ssl, 200, "OK",
            "{\"user_id\":\"" + json_escape(identity->user_id) +
                "\",\"name\":\"" + json_escape(identity->name) +
                "\",\"role\":\"" + json_escape(identity->role) +
                "\",\"identity_authority\":\"sister\"}");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    const auto destination = route(path, headers);
    // EXP01-B is intentionally direct-loopback only; never proxy private media from LAN.
    if (clean_path.rfind("/api/sound-lab/intelligence/", 0) == 0 ||
        destination.path.rfind("/api/sound-lab/intelligence/", 0) == 0) {
        fail(ssl, 403, "audio_intelligence_local_only");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }
    std::cerr << "gateway_route path=" << path << " upstream_port=" << destination.port
              << " upstream_path=" << destination.path << '\n';
    const auto length_header = header_value(headers, "Content-Length");
    const auto content_length =
        length_header.empty() ? std::size_t{0} : static_cast<std::size_t>(std::stoull(length_header));

    const int upstream = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(destination.port));
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (upstream < 0 || connect(upstream, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        if (upstream >= 0) {
            close(upstream);
        }
        fail(ssl, 502, "module_unavailable");
        SSL_shutdown(ssl);
        SSL_free(ssl);
        close(client);
        return;
    }

    const auto version = first_line.substr(path_end + 1);
    std::string forwarded = method + " " + destination.path + " " + version + "\r\n";
    std::size_t position = 0;
    while (position < headers.size()) {
        const auto end = headers.find("\r\n", position);
        const auto line = headers.substr(position, end == std::string::npos ? std::string::npos : end - position);
        const auto lowered = lower(line);
        if (lowered.rfind("connection:", 0) != 0 && lowered.rfind("x-sister-", 0) != 0) {
            forwarded += line + "\r\n";
        }
        if (end == std::string::npos) {
            break;
        }
        position = end + 2;
    }
    forwarded += "Connection: close\r\nX-Forwarded-Proto: https\r\n";
    if (identity) {
        forwarded += "X-Sister-User-Id: " + identity->user_id + "\r\n";
        forwarded += "X-Sister-User-Role: " + identity->role + "\r\n";
        forwarded += "X-Sister-Identity-Authority: " + identity->authority + "\r\n";
    }
    forwarded += "\r\n";
    const auto body_start = header_end + 4;
    forwarded.append(buffered.data() + body_start, buffered.size() - body_start);
    if (!send_socket(upstream, forwarded.data(), forwarded.size())) {
        close(upstream);
        fail(ssl, 502, "module_write_failed");
    } else {
        auto received_body = buffered.size() - body_start;
        while (received_body < content_length) {
            const auto count = SSL_read(ssl, chunk, sizeof(chunk));
            if (count <= 0 || !send_socket(upstream, chunk, static_cast<std::size_t>(count))) {
                break;
            }
            received_body += static_cast<std::size_t>(count);
        }
        while (true) {
            const auto count = recv(upstream, chunk, sizeof(chunk), 0);
            if (count <= 0 || !send_tls(ssl, chunk, static_cast<std::size_t>(count))) {
                break;
            }
        }
        close(upstream);
    }
    SSL_shutdown(ssl);
    SSL_free(ssl);
    close(client);
}

std::string argument(int argc, char** argv, std::string_view name, const std::string& fallback) {
    for (int index = 1; index + 1 < argc; ++index) {
        if (argv[index] == name) {
            return argv[index + 1];
        }
    }
    return fallback;
}

std::vector<int> port_list(const std::string& value) {
    std::vector<int> ports;
    std::istringstream input(value);
    std::string item;
    while (std::getline(input, item, ',')) {
        try {
            const int port = std::stoi(item);
            if (port >= 1 && port <= 65535 &&
                std::find(ports.begin(), ports.end(), port) == ports.end()) {
                ports.push_back(port);
            }
        } catch (const std::exception&) {
        }
    }
    if (ports.empty()) {
        ports = {8000, 8001};
    }
    return ports;
}

} // namespace

int main(int argc, char** argv) {
    const auto bind_host = argument(argc, argv, "--bind-host", "127.0.0.1");
    const auto port = std::stoi(argument(argc, argv, "--port", "8443"));
    const auto certificate = argument(argc, argv, "--cert", "");
    const auto key = argument(argc, argv, "--key", "");
    const auto integration_token_file = argument(argc, argv, "--integration-token-file", "");
    const auto sister_ports = port_list(argument(argc, argv, "--sister-ports", "8000,8001"));
    const auto integration_token = read_secret(integration_token_file);
    if (certificate.empty() || key.empty() || integration_token_file.empty()) {
        std::cerr << "certificate_key_and_integration_token_file_required\n";
        return 1;
    }
    if (integration_token.size() < 32) {
        std::cerr << "integration_token_invalid\n";
        return 1;
    }
    SSL_CTX* context = SSL_CTX_new(TLS_server_method());
    SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION);
    if (SSL_CTX_use_certificate_file(context, certificate.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(context, key.c_str(), SSL_FILETYPE_PEM) != 1) {
        ERR_print_errors_fp(stderr);
        SSL_CTX_free(context);
        return 1;
    }

    const int server = socket(AF_INET, SOCK_STREAM, 0);
    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    inet_pton(AF_INET, bind_host.c_str(), &address.sin_addr);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    if (bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(server, 64) != 0) {
        std::cerr << "gateway_bind_failed port=" << port << '\n';
        close(server);
        SSL_CTX_free(context);
        return 1;
    }
    std::signal(SIGINT, stop);
    std::cout << "sister_studio_gateway url=https://" << bind_host << ":" << port << '\n';
    while (running) {
        const int client = accept(server, nullptr, nullptr);
        if (client >= 0) {
            std::thread(handle_client, client, context, integration_token, sister_ports).detach();
        }
    }
    close(server);
    SSL_CTX_free(context);
    return 0;
}

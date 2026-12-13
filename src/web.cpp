// ============================================================================
//  Djavi - servidor web HTTP embutido no compilador
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 13/12/2026 - GPLv2
//
//  "djavi --web <porta>" transforma o compilador em um servidor de aplicacoes
//  web. Ele lista o diretorio onde foi iniciado e executa arquivos .dj na
//  maquina virtual (index.dj por padrao). Ao navegador so chega o que
//  write/writeln imprimiu; o codigo-fonte .dj nunca e servido.
// ============================================================================
#include "web.hpp"
#include "webapi.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
using socket_t = SOCKET;
using socklen_t_dj = int;
#define DJAVI_INVALID_SOCK INVALID_SOCKET
#define DJAVI_CLOSE_SOCKET closesocket
#else
using socket_t = int;
using socklen_t_dj = socklen_t;
#define DJAVI_INVALID_SOCK (-1)
#define DJAVI_CLOSE_SOCKET ::close
#endif

constexpr std::size_t MAX_HEADER_BYTES = 4 * 1024 * 1024;
constexpr std::size_t MAX_BODY_BYTES = 64 * 1024 * 1024;

std::string toLowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '+') {
            out.push_back(' ');
        } else if (c == '%' && i + 2 < s.size()) {
            int hi = hexValue(s[i + 1]);
            int lo = hexValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            } else {
                out.push_back(c);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string urlEncodeComponent(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string urlEncodePath(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    std::size_t start = 0;
    while (start <= s.size()) {
        std::size_t slash = s.find('/', start);
        std::string part = slash == std::string::npos
                               ? s.substr(start)
                               : s.substr(start, slash - start);
        out += urlEncodeComponent(part);
        if (slash == std::string::npos) break;
        out.push_back('/');
        start = slash + 1;
    }
    return out;
}

std::string htmlEscape(const std::string& s) {    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out.push_back(c);
        }
    }
    return out;
}

std::string nowStamp() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M", &tmv);
    return std::string(buf);
}

std::string reasonPhrase(int status) {
    switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    default: return "OK";
    }
}

std::string mimeFromPath(const fs::path& path) {
    std::string ext = toLowerCopy(path.extension().string());
    if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
    if (ext == ".txt" || ext == ".log" || ext == ".md") return "text/plain; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".pdf") return "application/pdf";
    if (ext == ".zip") return "application/zip";
    if (ext == ".mp3") return "audio/mpeg";
    if (ext == ".mp4") return "video/mp4";
    if (ext == ".wasm") return "application/wasm";
    return "application/octet-stream";
}

bool sendAll(socket_t s, const char* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
        std::size_t chunk = std::min<std::size_t>(len - sent, 1u << 20);
        int n = ::send(s, data + sent, static_cast<int>(chunk), 0);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool sendAll(socket_t s, const std::string& data) {
    return sendAll(s, data.data(), data.size());
}

std::string readWholeBinary(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::string();
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void parseParams(const std::string& text,
                 std::unordered_map<std::string, std::string>& out) {
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t amp = text.find('&', start);
        std::string pair = (amp == std::string::npos)
                               ? text.substr(start)
                               : text.substr(start, amp - start);
        if (!pair.empty()) {
            std::size_t eq = pair.find('=');
            std::string key = eq == std::string::npos ? pair : pair.substr(0, eq);
            std::string value = eq == std::string::npos ? "" : pair.substr(eq + 1);
            out[urlDecode(key)] = urlDecode(value);
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
}

void parseCookies(const std::string& header,
                  std::unordered_map<std::string, std::string>& out) {
    std::size_t start = 0;
    while (start <= header.size()) {
        std::size_t semi = header.find(';', start);
        std::string part = (semi == std::string::npos)
                               ? header.substr(start)
                               : header.substr(start, semi - start);
        part = trimCopy(part);
        if (!part.empty()) {
            std::size_t eq = part.find('=');
            if (eq != std::string::npos) {
                std::string key = trimCopy(part.substr(0, eq));
                std::string value = trimCopy(part.substr(eq + 1));
                if (key.size() >= 2 && key.front() == '"' && key.back() == '"')
                    key = key.substr(1, key.size() - 2);
                if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
                    value = value.substr(1, value.size() - 2);
                out[key] = value;
            }
        }
        if (semi == std::string::npos) break;
        start = semi + 1;
    }
}

std::string attrValue(const std::string& header, const std::string& name) {
    std::string needle = name + "=\"";
    std::size_t p = header.find(needle);
    while (p != std::string::npos) {
        if (p == 0 || header[p - 1] == ' ' || header[p - 1] == ';' ||
            header[p - 1] == '\t')
            break;
        p = header.find(needle, p + 1);
    }
    if (p == std::string::npos) return std::string();
    p += needle.size();
    std::size_t end = header.find('"', p);
    if (end == std::string::npos) return std::string();
    return header.substr(p, end - p);
}

void parseMultipart(const std::string& body, const std::string& boundary,
                    std::unordered_map<std::string, std::string>& post,
                    std::unordered_map<std::string, std::vector<std::uint8_t>>& files) {
    if (boundary.empty()) return;
    const std::string delim = "--" + boundary;
    std::size_t pos = 0;
    while (true) {
        std::size_t b = body.find(delim, pos);
        if (b == std::string::npos) break;
        std::size_t start = b + delim.size();
        if (body.compare(start, 2, "--") == 0) break;
        if (body.compare(start, 2, "\r\n") == 0) start += 2;
        std::size_t next = body.find(delim, start);
        if (next == std::string::npos) break;
        std::string part = body.substr(start, next - start);
        if (part.size() >= 2 && part.compare(part.size() - 2, 2, "\r\n") == 0)
            part.resize(part.size() - 2);

        std::size_t hdrEnd = part.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) {
            std::string headers = part.substr(0, hdrEnd);
            std::string content = part.substr(hdrEnd + 4);
            std::string field = attrValue(headers, "name");
            std::string filename = attrValue(headers, "filename");
            if (!field.empty()) {
                if (!filename.empty()) {
                    files[field] = std::vector<std::uint8_t>(content.begin(),
                                                             content.end());
                } else {
                    post[field] = content;
                }
            }
        }
        pos = next;
    }
}

std::string serverBanner(const std::string& version) {
    std::ifstream in(".djavi");
    if (in) {
        std::string line;
        if (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            line = trimCopy(line);
            if (!line.empty()) return line;
        }
    }
    return "Djavi " + version;
}

struct ParsedRequest {
    std::string method = "GET";
    std::string target = "/";
    std::string path = "/";
    std::string query;
    std::string version = "HTTP/1.1";
    std::unordered_map<std::string, std::string> headers;
    std::unordered_map<std::string, std::string> get;
    std::unordered_map<std::string, std::string> post;
    std::unordered_map<std::string, std::string> cookies;
    std::unordered_map<std::string, std::vector<std::uint8_t>> files;
    std::string body;
};

struct Response {
    int status = 200;
    std::string contentType = "text/html; charset=utf-8";
    std::string body;
    std::string location;
    std::vector<std::string> setCookies;
};

bool recvUntil(socket_t s, std::string& buffer, std::size_t want) {
    while (buffer.size() < want) {
        char tmp[8192];
        int n = ::recv(s, tmp, sizeof(tmp), 0);
        if (n <= 0) return false;
        buffer.append(tmp, static_cast<std::size_t>(n));
        if (buffer.size() > MAX_HEADER_BYTES + MAX_BODY_BYTES) return false;
    }
    return true;
}

bool readRequest(socket_t s, ParsedRequest& req, int& errorStatus) {
    errorStatus = 0;
    std::string buffer;
    std::size_t headerEnd = 0;
    while (true) {
        headerEnd = buffer.find("\r\n\r\n");
        if (headerEnd != std::string::npos) break;
        char tmp[8192];
        int n = ::recv(s, tmp, sizeof(tmp), 0);
        if (n <= 0) return false;
        buffer.append(tmp, static_cast<std::size_t>(n));
        if (buffer.size() > MAX_HEADER_BYTES) {
            errorStatus = 431;
            return true;
        }
    }
    headerEnd += 4;

    std::string head = buffer.substr(0, headerEnd);
    std::string rest = buffer.substr(headerEnd);

    std::size_t lineEnd = head.find("\r\n");
    if (lineEnd == std::string::npos) {
        errorStatus = 400;
        return true;
    }
    std::string requestLine = head.substr(0, lineEnd);
    std::istringstream rl(requestLine);
    if (!(rl >> req.method >> req.target >> req.version)) {
        errorStatus = 400;
        return true;
    }

    std::size_t pos = lineEnd + 2;
    while (pos < head.size()) {
        std::size_t end = head.find("\r\n", pos);
        if (end == std::string::npos) end = head.size();
        std::string line = head.substr(pos, end - pos);
        pos = end + 2;
        if (line.empty()) break;
        std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = toLowerCopy(trimCopy(line.substr(0, colon)));
        std::string value = trimCopy(line.substr(colon + 1));
        if (key == "cookie") {
            if (req.headers.count("cookie"))
                req.headers["cookie"] += "; " + value;
            else
                req.headers["cookie"] = value;
        } else {
            req.headers[key] = value;
        }
    }

    std::size_t contentLength = 0;
    auto cl = req.headers.find("content-length");
    if (cl != req.headers.end()) {
        try {
            contentLength = static_cast<std::size_t>(std::stoull(cl->second));
        } catch (...) {
            contentLength = 0;
        }
    }
    if (contentLength > MAX_BODY_BYTES) {
        errorStatus = 413;
        return true;
    }
    if (!recvUntil(s, rest, contentLength)) return false;
    req.body = rest.substr(0, std::min(contentLength, rest.size()));
    return true;
}

void parseRequestFields(ParsedRequest& req) {
    std::string target = req.target;
    if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0) {
        std::size_t slash = target.find('/', target.find("://") + 3);
        target = slash == std::string::npos ? "/" : target.substr(slash);
    }
    std::size_t q = target.find('?');
    std::string rawPath = q == std::string::npos ? target : target.substr(0, q);
    req.query = q == std::string::npos ? "" : target.substr(q + 1);
    if (rawPath.empty()) rawPath = "/";
    req.path = urlDecode(rawPath);

    if (!req.query.empty()) parseParams(req.query, req.get);

    auto ck = req.headers.find("cookie");
    if (ck != req.headers.end()) parseCookies(ck->second, req.cookies);

    auto ct = req.headers.find("content-type");
    std::string contentType = ct == req.headers.end()
                                  ? ""
                                  : toLowerCopy(ct->second);
    if (contentType.find("application/x-www-form-urlencoded") != std::string::npos) {
        parseParams(req.body, req.post);
    } else if (contentType.find("multipart/form-data") != std::string::npos) {
        std::size_t b = contentType.find("boundary=");
        if (b != std::string::npos) {
            std::string boundary = trimCopy(ct->second.substr(
                ct->second.find("boundary=") + 9));
            if (boundary.size() >= 2 && boundary.front() == '"' &&
                boundary.back() == '"')
                boundary = boundary.substr(1, boundary.size() - 2);
            parseMultipart(req.body, boundary, req.post, req.files);
        }
    }
}

std::string errorPage(const std::string& title, const std::string& detail) {
    std::ostringstream o;
    o << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>"
      << htmlEscape(title) << "</title></head><body><h1>"
      << htmlEscape(title) << "</h1><pre>" << htmlEscape(detail)
      << "</pre></body></html>";
    return o.str();
}

std::string directoryListing(const fs::path& dir, const std::string& urlPath,
                             const std::string& banner) {
    std::string shown = urlPath.empty() ? "/" : urlPath;
    std::ostringstream o;
    o << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Indice de "
      << htmlEscape(shown) << "</title></head><body><h1>Indice de "
      << htmlEscape(shown) << "</h1><hr><p>Servidor: " << htmlEscape(banner)
      << "</p><ul>";

    if (shown != "/")
        o << "<li><a href=\"../\">../</a></li>";

    std::vector<fs::directory_entry> entries;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const fs::directory_entry& a, const fs::directory_entry& b) {
                  std::error_code e1, e2;
                  bool da = a.is_directory(e1);
                  bool db = b.is_directory(e2);
                  if (da != db) return da;
                  return a.path().filename().string() <
                         b.path().filename().string();
              });

    for (const auto& entry : entries) {
        std::string name = entry.path().filename().string();
        std::string ext = toLowerCopy(entry.path().extension().string());
        if (ext == ".djbc") continue;
        std::error_code e;
        bool isDir = entry.is_directory(e);
        std::string suffix = isDir ? "/" : "";
        o << "<li><a href=\"" << urlEncodeComponent(name) << suffix << "\">"
          << htmlEscape(name) << suffix << "</a>";
        if (!isDir) {
            auto size = entry.file_size(e);
            if (!e) o << " (" << size << " bytes)";
            if (ext == ".dj") o << " — executavel Djavi";
        }
        o << "</li>";
    }
    o << "</ul></body></html>";
    return o.str();
}

bool isForbiddenPath(const std::string& path) {
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t slash = path.find('/', start);
        std::string part = slash == std::string::npos
                               ? path.substr(start)
                               : path.substr(start, slash - start);
        if (part == "..") return true;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return false;
}

int executeDj(const fs::path& file, ParsedRequest& req, Response& resp) {
    std::vector<std::uint8_t> bytecode;
    std::string compileError;
    if (!djavi::compileFileToBytecode(file.string(), bytecode, compileError)) {
        resp.status = 500;
        resp.body = errorPage("Erro de compilacao", compileError);
        return 500;
    }

    djavi::WebRequest wr;
    wr.get = req.get;
    wr.post = req.post;
    wr.cookies = req.cookies;
    wr.files = req.files;

    int rc = djavi::runBytecodeWeb(bytecode, file.string(), wr);
    resp.setCookies = wr.setCookies;
    if (rc != 0) {
        resp.status = 500;
        resp.body = errorPage("Erro em tempo de execucao", wr.error);
        return 500;
    }
    resp.status = 200;
    resp.contentType = "text/html; charset=utf-8";
    resp.body = wr.output;
    return 200;
}

int routeRequest(ParsedRequest& req, const std::string& version, Response& resp) {
    parseRequestFields(req);

    if (req.method != "GET" && req.method != "POST") {
        resp.status = 405;
        resp.body = errorPage("Metodo nao suportado",
                              "Use GET ou POST.");
        return 405;
    }

    if (isForbiddenPath(req.path)) {
        resp.status = 403;
        resp.body = errorPage("Acesso negado",
                              "Caminho invalido.");
        return 403;
    }

    fs::path root = fs::current_path();
    std::string rel = req.path;
    while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
    if (rel.empty()) rel = ".";
    fs::path candidate = rel == "." ? root : root / rel;

    std::error_code ec;
    fs::path canon = fs::weakly_canonical(candidate, ec);
    if (ec) canon = candidate.lexically_normal();
    fs::path rootCanon = fs::weakly_canonical(root, ec);
    if (ec) rootCanon = root;
    std::string cs = canon.string();
    std::string rs = rootCanon.string();
    if (!rs.empty() && cs.compare(0, rs.size(), rs) != 0) {
        resp.status = 403;
        resp.body = errorPage("Acesso negado", "Fora do diretorio servido.");
        return 403;
    }

    std::string banner = serverBanner(version);

    if (fs::is_directory(canon, ec)) {
        fs::path index = canon / "index.dj";
        if (fs::is_regular_file(index, ec))
            return executeDj(index, req, resp);
        if (req.path.empty() || req.path.back() != '/') {
            resp.status = 301;
            resp.location = urlEncodePath(req.path) + "/";
            return 301;
        }
        resp.status = 200;
        resp.contentType = "text/html; charset=utf-8";
        resp.body = directoryListing(canon, req.path, banner);
        return 200;
    }

    if (!fs::is_regular_file(canon, ec)) {
        resp.status = 404;
        resp.body = errorPage("Nao encontrado",
                              "O caminho " + req.path + " nao existe.");
        return 404;
    }

    std::string ext = toLowerCopy(canon.extension().string());
    if (ext == ".dj")
        return executeDj(canon, req, resp);

    if (ext == ".djbc") {
        resp.status = 403;
        resp.body = errorPage("Acesso negado",
                              "Arquivos de bytecode nao podem ser baixados.");
        return 403;
    }

    std::string bytes = readWholeBinary(canon);
    resp.status = 200;
    resp.contentType = mimeFromPath(canon);
    resp.body = std::move(bytes);
    return 200;
}

void sendResponse(socket_t s, const Response& resp, const std::string& banner) {
    std::ostringstream head;
    head << "HTTP/1.1 " << resp.status << " " << reasonPhrase(resp.status)
         << "\r\n";
    head << "Server: " << banner << "\r\n";
    head << "Content-Type: " << resp.contentType << "\r\n";
    head << "Content-Length: " << resp.body.size() << "\r\n";
    head << "Connection: close\r\n";
    if (!resp.location.empty())
        head << "Location: " << resp.location << "\r\n";
    for (const auto& cookie : resp.setCookies)
        head << "Set-Cookie: " << cookie << "\r\n";
    head << "\r\n";
    std::string data = head.str();
    data += resp.body;
    sendAll(s, data);
}

int handleClient(socket_t conn, const std::string& clientIP,
                 const std::string& version, const std::string& banner) {
    ParsedRequest req;
    int errorStatus = 0;
    Response resp;
    if (!readRequest(conn, req, errorStatus)) return 0;
    if (errorStatus != 0) {
        resp.status = errorStatus;
        resp.body = errorPage("Requisicao invalida",
                              "Nao consegui ler a requisicao HTTP.");
        sendResponse(conn, resp, banner);
    } else {
        routeRequest(req, version, resp);
        sendResponse(conn, resp, banner);
    }

    std::string target = req.target.empty() ? "/" : req.target;
    std::string method = req.method.empty() ? "GET" : req.method;
    std::string httpVersion = req.version.empty() ? "HTTP/1.1" : req.version;
    std::cout << "[" << clientIP << "]: [" << nowStamp() << "] , \"" << method
              << " " << target << " " << httpVersion << "\" " << resp.status
              << "\n";
    std::cout.flush();
    return resp.status;
}

} // namespace

namespace djavi {

int runWebServer(int port, const std::string& version) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "Erro: nao consegui iniciar o Winsock.\n";
        return 1;
    }
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif

    socket_t listener = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listener == DJAVI_INVALID_SOCK) {
        std::cerr << "Erro: nao consegui criar o socket do servidor web.\n";
        return 1;
    }

    int opt = 1;
#ifdef _WIN32
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&opt), sizeof(opt));
#else
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<unsigned short>(port));

    if (::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::cerr << "Erro: nao consegui abrir a porta " << port
                  << ". Ela ja esta em uso?\n";
        DJAVI_CLOSE_SOCKET(listener);
        return 1;
    }
    if (::listen(listener, 16) != 0) {
        std::cerr << "Erro: nao consegui escutar na porta " << port << ".\n";
        DJAVI_CLOSE_SOCKET(listener);
        return 1;
    }

    std::error_code ec;
    std::string banner = serverBanner(version);
    std::cout << "Djavi " << version << " - servidor web em http://0.0.0.0:"
              << port << "/\n";
    std::cout << "Diretorio servido: " << fs::current_path(ec).string() << "\n";
    std::cout << "Versao informada ao navegador: " << banner << "\n";
    std::cout << "Pressione Ctrl+C para encerrar.\n";
    std::cout.flush();

    while (true) {
        sockaddr_in clientAddr{};
        socklen_t_dj clientLen = sizeof(clientAddr);
        socket_t conn = ::accept(listener,
                                 reinterpret_cast<sockaddr*>(&clientAddr),
                                 &clientLen);
        if (conn == DJAVI_INVALID_SOCK) continue;

        char ipText[64] = "desconhecido";
        ::inet_ntop(AF_INET, &clientAddr.sin_addr, ipText, sizeof(ipText));

        handleClient(conn, ipText, version, banner);
        DJAVI_CLOSE_SOCKET(conn);
    }

    DJAVI_CLOSE_SOCKET(listener);
    return 0;
}

} // namespace djavi

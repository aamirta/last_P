#include <string>
#include <fstream>
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <cstring>
#include <vector>
#include <sstream>
#include <cstdlib>
#include <map>
#include <set>
#include <climits>

#include "server.hpp"

// Helper function to remove trailing semicolon
std::string removeSemicolon(const std::string &str)
{
    std::string result = str;
    if (!result.empty() && result[result.length() - 1] == ';')
        result.erase(result.length() - 1);
    return result;
}

// Helper function to check if string ends with semicolon
bool endsWithSemicolon(const std::string &str)
{
    return !str.empty() && str[str.length() - 1] == ';';
}

// Helper function to set up allowed directives
void setupAllowedDirectives(std::set<std::string> &allowedServerDirectives, std::set<std::string> &allowedLocationDirectives, std::set<std::string> &specialDirectives)
{
    // Server directives
    allowedServerDirectives.insert("listen");
    allowedServerDirectives.insert("host");
    allowedServerDirectives.insert("root");
    allowedServerDirectives.insert("server_name");
    allowedServerDirectives.insert("index");
    allowedServerDirectives.insert("error_page");
    allowedServerDirectives.insert("client_max_body_size");
    allowedServerDirectives.insert("location");

    // Location directives
    allowedLocationDirectives.insert("method");
    allowedLocationDirectives.insert("autoindex");
    allowedLocationDirectives.insert("root");
    allowedLocationDirectives.insert("index");
    allowedLocationDirectives.insert("upload_path");
    allowedLocationDirectives.insert("cgi_path");
    allowedLocationDirectives.insert("redirection");

    // Special directives
    specialDirectives.insert("location");
    specialDirectives.insert("server");
}

// Helper function to clean and preprocess a line
std::string cleanAndTrimLine(const std::string &line)
{
    std::string result = line;
    
    // Remove leading and trailing spaces and tabs
    while (!result.empty() && (result[0] == ' ' || result[0] == '\t'))
        result.erase(0, 1);
    while (!result.empty() && (result[result.size() - 1] == ' ' || result[result.size() - 1] == '\t'))
        result.erase(result.size() - 1, 1);

    // Remove everything after #
    size_t commentPos = result.find('#');
    if (commentPos != std::string::npos)
        result = result.substr(0, commentPos);

    return result;
}

// Helper function to check if line is a server declaration
bool isServerDeclaration(const std::string &cleanLine)
{
    return (cleanLine == "server" || cleanLine == "server{" || 
            cleanLine == "server;" || cleanLine == "server {");
}

// Helper function to handle server block opening
bool handleServerBlockOpening(std::ifstream &inputFile, const std::string &cleanLine, 
                             bool &inServerBlock, int &braceCount, int &lineNumber, 
                             ServerConfig &currentServer)
{
    if (cleanLine == "server")
    {
        std::string nextLine;
        while (std::getline(inputFile, nextLine))
        {
            lineNumber++;
            nextLine = cleanAndTrimLine(nextLine);

            if (nextLine.empty() || nextLine[0] == '#')
                continue;

            if (nextLine == "{;" || nextLine == "{")
            {
                if (inServerBlock)
                {
                    std::cerr << "Error: Line " << lineNumber << ": Nested server blocks are not allowed" << std::endl;
                    return false;
                }
                inServerBlock = true;
                braceCount++;
                break;
            }
            else
            {
                std::cerr << "Error: Line " << lineNumber << ": Expected '{' after server, got: '"
                          << nextLine << "'" << std::endl;
                return false;
            }
        }
    }
    else
    {
        inServerBlock = true;
        braceCount++;
    }

    if (inServerBlock)
    {
        currentServer = ServerConfig();
        currentServer.port = 80;
        currentServer.host = "localhost";
    }
    
    return true;
}

// Helper function to validate port number
bool validatePort(const std::string &portStr, int lineNumber)
{
    for (size_t i = 0; i < portStr.length(); i++)
    {
        if (!isdigit(portStr[i]))
        {
            std::cerr << "Error: Line " << lineNumber << ": Invalid port number: "
                      << portStr << std::endl;
            return false;
        }
    }
    
    int port = atoi(portStr.c_str());
    if (port <= 0 || port > 65535)
    {
        std::cerr << "Error: Line " << lineNumber << ": Port number out of range (1-65535): "
                  << port << std::endl;
        return false;
    }
    
    return true;
}

// Helper function to process listen directive
bool processListenDirective(std::istringstream &iss, ServerConfig &currentServer, int lineNumber)
{
    std::string listenValue;
    iss >> listenValue;
    listenValue = removeSemicolon(listenValue);
    
    size_t colonPos = listenValue.find(":");
    if (colonPos != std::string::npos)
    {
        std::string hostPart = listenValue.substr(0, colonPos);
        std::string portPart = listenValue.substr(colonPos + 1);
        
        if (!hostPart.empty())
            currentServer.host = hostPart;
        
        if (portPart.empty())
        {
            std::cerr << "Error: Line " << lineNumber << ": Missing port number after ':'" << std::endl;
            return false;
        }
        
        if (!validatePort(portPart, lineNumber))
            return false;
        
        currentServer.port = atoi(portPart.c_str());
    }
    else
    {
        if (!validatePort(listenValue, lineNumber))
            return false;
        
        currentServer.port = atoi(listenValue.c_str());
    }
    
    return true;
}

// Helper function to process method directive
bool processMethodDirective(std::istringstream &iss, LocationConfig *currentLocation, int lineNumber)
{
    std::set<std::string> allowedMethods;
    allowedMethods.insert("GET");
    allowedMethods.insert("POST");
    allowedMethods.insert("DELETE");

    std::string method;
    while (iss >> method)
    {
        method = removeSemicolon(method);
        std::stringstream methodStream(method);
        std::string singleMethod;

        while (std::getline(methodStream, singleMethod, ','))
        {
            // Trim whitespace
            while (!singleMethod.empty() && (singleMethod[0] == ' ' || singleMethod[0] == '\t'))
                singleMethod.erase(0, 1);
            while (!singleMethod.empty() && (singleMethod[singleMethod.size() - 1] == ' ' || singleMethod[singleMethod.size() - 1] == '\t'))
                singleMethod.erase(singleMethod.size() - 1, 1);

            if (!singleMethod.empty())
            {
                if (allowedMethods.find(singleMethod) == allowedMethods.end())
                {
                    std::cerr << "Error: Line " << lineNumber << ": Invalid HTTP method '"
                              << singleMethod << "'. Allowed methods are: GET, POST, DELETE" << std::endl;
                    return false;
                }
                currentLocation->methods.push_back(singleMethod);
            }
        }
    }
    return true;
}

// Helper function to process error_page directive
bool processErrorPageDirective(std::istringstream &iss, ServerConfig &currentServer, int lineNumber)
{
    std::string token;
    std::vector<int> error_codes;
    std::string path;
    bool found_path = false;

    while (iss >> token)
    {
        bool isSemicolonRemoved = false;
        if (!token.empty() && token[token.size() - 1] == ';')
        {
            token.erase(token.size() - 1);
            isSemicolonRemoved = true;
        }

        // Check if token is a valid error code (all digits)
        bool isValidErrorCode = !token.empty();
        for (size_t i = 0; i < token.length(); i++)
        {
            if (!isdigit(token[i]))
            {
                isValidErrorCode = false;
                break;
            }
        }

        if (isValidErrorCode)
        {
            int code = atoi(token.c_str());
            // Validate HTTP error code range
            if (code >= 300 && code <= 599)
            {
                error_codes.push_back(code);
            }
            else
            {
                std::cerr << "Error: Line " << lineNumber << ": Invalid HTTP error code: " << code << std::endl;
                return false;
            }
        }
        else if (!found_path)
        {
            // This should be the file path
            if (token.find('/') != std::string::npos || token.find('.') != std::string::npos)
            {
                path = token;
                found_path = true;
            }
            else
            {
                std::cerr << "Error: Line " << lineNumber << ": Invalid token in error_page directive: '" << token << "'" << std::endl;
                return false;
            }
        }
        else
        {
            std::cerr << "Error: Line " << lineNumber << ": Unexpected token after file path in error_page directive: '" << token << "'" << std::endl;
            return false;
        }

        if (isSemicolonRemoved)
            break;
    }

    if (error_codes.empty())
    {
        std::cerr << "Error: Line " << lineNumber << ": No valid error codes found in error_page directive" << std::endl;
        return false;
    }

    if (path.empty())
    {
        std::cerr << "Error: Line " << lineNumber << ": No file path specified in error_page directive" << std::endl;
        return false;
    }

    // Store the error page mappings
    for (size_t i = 0; i < error_codes.size(); i++)
    {
        currentServer.error_pages[error_codes[i]] = path;
    }
    
    return true;
}

// Helper function to process client_max_body_size directive
bool processClientMaxBodySizeDirective(std::istringstream &iss, ServerConfig &currentServer, int lineNumber)
{
    std::string size;
    iss >> size;
    size = removeSemicolon(size);

    if (!size.empty())
    {
        for (size_t i = 0; i < size.length(); i++)
        {
            if (!isdigit(size[i]))
            {
                std::cerr << "Error: Line " << lineNumber << ": Invalid client_max_body_size value: "
                          << size << std::endl;
                return false;
            }
        }
        currentServer.client_max_body_size = atoll(size.c_str());
    }
    else
    {
        std::cerr << "Error: Line " << lineNumber << ": Missing value for client_max_body_size" << std::endl;
        return false;
    }
    
    return true;
}

// Helper function to handle closing braces
bool handleClosingBrace(bool &inLocationBlock, bool &inServerBlock,
                       int &locationBraceCount, int &braceCount, LocationConfig *&currentLocation,
                       ServerConfig &currentServer, std::vector<ServerConfig> &servers, int lineNumber)
{
    if (inLocationBlock)
    {
        locationBraceCount--;
        if (locationBraceCount == 0)
        {
            inLocationBlock = false;
            currentLocation = NULL;
        }
    }
    else if (inServerBlock)
    {
        braceCount--;
        if (braceCount == 0)
        {
            // Check for duplicate server (same port and server_name)
            for (size_t i = 0; i < servers.size(); i++)
            {
                if (servers[i].port == currentServer.port &&
                    servers[i].server_name == currentServer.server_name)
                {
                    std::cerr << "Error: Line " << lineNumber << ": Duplicate server configuration found. "
                              << "Server with port " << currentServer.port
                              << " and server_name '" << currentServer.server_name
                              << "' already exists" << std::endl;
                    return false;
                }
            }
            servers.push_back(currentServer);
            inServerBlock = false;
        }
    }
    else
    {
        std::cerr << "Error: Line " << lineNumber << ": Unexpected closing brace outside of any block" << std::endl;
        return false;
    }
    
    return true;
}

// Helper function to process autoindex directive
bool processAutoindexDirective(std::istringstream &iss, LocationConfig *currentLocation, int lineNumber)
{
    std::string value;
    iss >> value;
    value = removeSemicolon(value);

    if (value != "on" && value != "off")
    {
        std::cerr << "Error: Line " << lineNumber << ": Invalid autoindex value '"
                  << value << "'. Must be 'on' or 'off'" << std::endl;
        return false;
    }
    currentLocation->autoindex = (value == "on");
    return true;
}

// Helper function to process simple string directives
void processSimpleStringDirective(std::istringstream &iss, std::string &target)
{
    std::string value;
    iss >> value;
    target = removeSemicolon(value);
}

// Helper function to process index directive
void processIndexDirective(std::istringstream &iss, std::vector<std::string> &indexVector)
{
    std::string index;
    while (iss >> index)
    {
        index = removeSemicolon(index);
        indexVector.push_back(index);
    }
}

// Helper function to process redirection directive
bool processRedirectionDirective(std::istringstream &iss, LocationConfig *currentLocation, int lineNumber)
{
    std::string redirectionUrl;
    iss >> redirectionUrl;

    if (redirectionUrl.empty())
    {
        std::cerr << "Error: Line " << lineNumber << ": Missing URL for redirection directive" << std::endl;
        return false;
    }

    currentLocation->redirection = removeSemicolon(redirectionUrl);

    if (currentLocation->redirection.empty())
    {
        std::cerr << "Error: Line " << lineNumber << ": Empty redirection URL" << std::endl;
        return false;
    }
    
    return true;
}

// Helper function to process location directives
bool processLocationDirective(std::istringstream &iss, LocationConfig *currentLocation, 
                             const std::string &directive, int lineNumber)
{
    if (directive == "method")
    {
        return processMethodDirective(iss, currentLocation, lineNumber);
    }
    else if (directive == "autoindex")
    {
        return processAutoindexDirective(iss, currentLocation, lineNumber);
    }
    else if (directive == "root")
    {
        processSimpleStringDirective(iss, currentLocation->root);
    }
    else if (directive == "index")
    {
        processIndexDirective(iss, currentLocation->index);
    }
    else if (directive == "upload_path")
    {
        processSimpleStringDirective(iss, currentLocation->upload_path);
    }
    else if (directive == "cgi_path")
    {
        processSimpleStringDirective(iss, currentLocation->cgi_path);
    }
    else if (directive == "redirection")
    {
        return processRedirectionDirective(iss, currentLocation, lineNumber);
    }
    
    return true;
}

// Helper function to validate final parsing state
bool validateFinalState(int braceCount, int locationBraceCount)
{
    if (braceCount != 0)
    {
        std::cerr << "Error: Missing closing brace for server block" << std::endl;
        return false;
    }

    if (locationBraceCount != 0)
    {
        std::cerr << "Error: Missing closing brace for location block" << std::endl;
        return false;
    }
    
    return true;
}

// Forward declaration for parseLocationPath
bool parseLocationPath(std::istringstream &iss, std::ifstream &inputFile, LocationConfig &loc, 
                      bool &inLocationBlock, int &locationBraceCount, int &lineNumber);

// Helper function to process server directives
bool processServerDirective(std::istringstream &iss, std::ifstream &inputFile, ServerConfig &currentServer, 
                           const std::string &directive, bool &inLocationBlock, int &locationBraceCount, 
                           LocationConfig *&currentLocation, int lineNumber)
{
    if (directive == "listen")
    {
        return processListenDirective(iss, currentServer, lineNumber);
    }
    else if (directive == "host")
    {
        processSimpleStringDirective(iss, currentServer.host);
    }
    else if (directive == "root")
    {
        processSimpleStringDirective(iss, currentServer.root);
    }
    else if (directive == "server_name")
    {
        processSimpleStringDirective(iss, currentServer.server_name);
    }
    else if (directive == "index")
    {
        processIndexDirective(iss, currentServer.index_files);
    }
    else if (directive == "location")
    {
        // Check if we're already in a location block
        if (inLocationBlock)
        {
            std::cerr << "Error: Line " << lineNumber << ": Found new location block before closing previous one" << std::endl;
            return false;
        }

        LocationConfig loc;
        if (!parseLocationPath(iss, inputFile, loc, inLocationBlock, locationBraceCount, lineNumber))
            return false;

        // Add the location to the current server's locations vector
        currentServer.locations.push_back(loc);
        currentLocation = &currentServer.locations.back();
    }
    else if (directive == "error_page")
    {
        return processErrorPageDirective(iss, currentServer, lineNumber);
    }
    else if (directive == "client_max_body_size")
    {
        return processClientMaxBodySizeDirective(iss, currentServer, lineNumber);
    }
    
    return true;
}

// Helper function to parse location path and handle braces
bool parseLocationPath(std::istringstream &iss, std::ifstream &inputFile, LocationConfig &loc, 
                      bool &inLocationBlock, int &locationBraceCount, int &lineNumber)
{
    std::string restOfLine;
    std::getline(iss, restOfLine);

    // Trim whitespace from both ends
    size_t start = restOfLine.find_first_not_of(" \t");
    size_t end = restOfLine.find_last_not_of(" \t");
    if (start != std::string::npos)
        restOfLine = restOfLine.substr(start, end - start + 1);
    else
        restOfLine.clear();

    // Remove trailing semicolon if present
    if (!restOfLine.empty() && restOfLine[restOfLine.size() - 1] == ';')
        restOfLine.erase(restOfLine.size() - 1, 1);

    // Find opening brace in the line
    size_t bracePos = restOfLine.find('{');
    if (bracePos != std::string::npos)
    {
        // Split into path and potential brace
        std::string pathPart = restOfLine.substr(0, bracePos);

        // Trim trailing whitespace from path
        size_t pathEnd = pathPart.find_last_not_of(" \t");
        if (pathEnd != std::string::npos)
            pathPart = pathPart.substr(0, pathEnd + 1);
        else
            pathPart.clear();

        // Validate that pathPart contains only one word (the location path)
        std::istringstream pathStream(pathPart);
        std::string firstToken, secondToken;
        pathStream >> firstToken;
        
        if (firstToken.empty())
        {
            std::cerr << "Error: Line " << lineNumber << ": Missing location path" << std::endl;
            return false;
        }
        
        if (pathStream >> secondToken)
        {
            std::cerr << "Error: Line " << lineNumber << ": Invalid location directive syntax. "
                      << "Expected 'location <path> {', got extra tokens: '"
                      << secondToken << "'" << std::endl;
            return false;
        }
        
        loc.path = firstToken;

        // Check for content after brace
        std::string afterBrace = restOfLine.substr(bracePos + 1);
        size_t contentPos = afterBrace.find_first_not_of(" \t");
        if (contentPos != std::string::npos)
        {
            std::cerr << "Error: Line " << lineNumber << ": Unexpected content after '{' in location block: "
                      << afterBrace << std::endl;
            return false;
        }
        inLocationBlock = true;
        locationBraceCount++;
    }
    else
    {
        // No brace found in this line, validate that we only have one path token
        std::istringstream pathStream(restOfLine);
        std::string firstToken, secondToken;
        pathStream >> firstToken;
        
        if (firstToken.empty())
        {
            std::cerr << "Error: Line " << lineNumber << ": Missing location path" << std::endl;
            return false;
        }
        
        if (pathStream >> secondToken)
        {
            std::cerr << "Error: Line " << lineNumber << ": Invalid location directive syntax. "
                      << "Expected 'location <path>', got extra tokens: '"
                      << secondToken << "'" << std::endl;
            return false;
        }
        
        loc.path = firstToken;

        // Check next line for opening brace with proper trimming
        std::string nextLine;
        while (std::getline(inputFile, nextLine))
        {
            lineNumber++;
            // Trim leading and trailing whitespace
            size_t lineStart = nextLine.find_first_not_of(" \t");
            if (lineStart == std::string::npos)
            {
                continue; // Skip empty lines
            }
            size_t lineEnd = nextLine.find_last_not_of(" \t");
            nextLine = nextLine.substr(lineStart, lineEnd - lineStart + 1);

            // Remove trailing semicolon if present
            if (!nextLine.empty() && nextLine[nextLine.size() - 1] == ';')
                nextLine.erase(nextLine.size() - 1, 1);

            if (nextLine.empty() || nextLine[0] == '#')
                continue;

            if (nextLine == "{")
            {
                inLocationBlock = true;
                locationBraceCount++;
                break;
            }
            else
            {
                std::cerr << "Error: Line " << lineNumber << ": Expected '{' after location path, got: '"
                          << nextLine << "'" << std::endl;
                return false;
            }
        }
    }

    if (!inLocationBlock)
    {
        std::cerr << "Error: Line " << lineNumber << ": Missing opening brace for location block" << std::endl;
        return false;
    }
    
    return true;
}

std::vector<ServerConfig> check_configfile(const std::string &config_file)
{
    std::ifstream inputFile(config_file.c_str());
    if (!inputFile.is_open())
    {
        std::cerr << "Error: Could not open file " << config_file << std::endl;
        return std::vector<ServerConfig>(); // Return empty vector on error
    }

    // Define allowed directives
    std::set<std::string> allowedServerDirectives;
    std::set<std::string> allowedLocationDirectives;
    std::set<std::string> specialDirectives;
    
    setupAllowedDirectives(allowedServerDirectives, allowedLocationDirectives, specialDirectives);

    std::string line;
    std::vector<ServerConfig> servers;
    ServerConfig currentServer;
    LocationConfig *currentLocation = NULL;
    bool inServerBlock = false;
    bool inLocationBlock = false;
    int braceCount = 0;
    int locationBraceCount = 0;
    int lineNumber = 0;

    while (std::getline(inputFile, line))
    {
        lineNumber++;
        std::string cleanedLine = cleanAndTrimLine(line);
        std::string originalLine = line; // Keep a copy of the original line for error reporting

        if (cleanedLine.empty())
            continue;

        // Check if line contains "server" and "{" in any format
        if (isServerDeclaration(cleanedLine))
        {
            // For server declarations, we don't require a semicolon
            if (!handleServerBlockOpening(inputFile, cleanedLine, inServerBlock, braceCount, lineNumber, currentServer))
                return std::vector<ServerConfig>();
        }
        else if (cleanedLine == "}" || cleanedLine == "};")
        {
            if (!handleClosingBrace(inLocationBlock, inServerBlock, locationBraceCount, 
                                   braceCount, currentLocation, currentServer, servers, lineNumber))
                return std::vector<ServerConfig>();
        }
        else if (inServerBlock)
        {
            std::istringstream iss(cleanedLine);
            std::string directive;
            iss >> directive;

            // Check if this is a directive that needs special handling
            bool isSpecialDirective = specialDirectives.find(directive) != specialDirectives.end();

            if (inLocationBlock && currentLocation != NULL)
            {
                // Check if directive is allowed in location blocks
                if (allowedLocationDirectives.find(directive) == allowedLocationDirectives.end())
                {
                    std::cerr << "Error: Line " << lineNumber << ": Unknown directive '"
                              << directive << "' in location block" << std::endl;
                    return std::vector<ServerConfig>();
                }

                // For location block directives, ensure they end with semicolon (unless special)
                if (!isSpecialDirective && !endsWithSemicolon(cleanedLine))
                {
                    std::cerr << "Error: Line " << lineNumber << ": Missing semicolon at the end of directive: '"
                              << originalLine << "'" << std::endl;
                    return std::vector<ServerConfig>();
                }

                // Remove trailing semicolon now that we've checked it
                if (!cleanedLine.empty() && cleanedLine[cleanedLine.size() - 1] == ';')
                    cleanedLine.erase(cleanedLine.size() - 1, 1);

                if (directive == "method")
                {
                    if (!processLocationDirective(iss, currentLocation, directive, lineNumber))
                        return std::vector<ServerConfig>();
                }
                else if (directive == "autoindex")
                {
                    if (!processLocationDirective(iss, currentLocation, directive, lineNumber))
                        return std::vector<ServerConfig>();
                }
                else if (directive == "root")
                {
                    processLocationDirective(iss, currentLocation, directive, lineNumber);
                }
                else if (directive == "index")
                {
                    processLocationDirective(iss, currentLocation, directive, lineNumber);
                }
                else if (directive == "upload_path")
                {
                    processLocationDirective(iss, currentLocation, directive, lineNumber);
                }
                else if (directive == "cgi_path")
                {
                    processLocationDirective(iss, currentLocation, directive, lineNumber);
                }
                else if (directive == "redirection")
                {
                    if (!processLocationDirective(iss, currentLocation, directive, lineNumber))
                        return std::vector<ServerConfig>();
                }
            }
            else
            {
                // Check if directive is allowed in server blocks
                if (allowedServerDirectives.find(directive) == allowedServerDirectives.end())
                {
                    std::cerr << "Error: Line " << lineNumber << ": Unknown directive '"
                              << directive << "' in server block" << std::endl;
                    return std::vector<ServerConfig>();
                }

                // For server block directives, ensure they end with semicolon (unless special)
                if (!isSpecialDirective && !endsWithSemicolon(cleanedLine))
                {
                    std::cerr << "Error: Line " << lineNumber << ": Missing semicolon at the end of directive: '"
                              << originalLine << "'" << std::endl;
                    return std::vector<ServerConfig>();
                }

                // Now that we've checked for semicolon, remove it for processing
                if (!cleanedLine.empty() && cleanedLine[cleanedLine.size() - 1] == ';')
                    cleanedLine.erase(cleanedLine.size() - 1, 1);

                if (!processServerDirective(iss, inputFile, currentServer, directive, inLocationBlock, 
                                           locationBraceCount, currentLocation, lineNumber))
                    return std::vector<ServerConfig>();
            }
        }
        else
        {
            std::cerr << "Error: Line " << lineNumber << ": Unexpected content outside of server block: '"
                      << cleanedLine << "'" << std::endl;
            return std::vector<ServerConfig>();
        }
    }

    // Check for unclosed blocks
    if (!validateFinalState(braceCount, locationBraceCount))
        return std::vector<ServerConfig>();

    return servers;
}
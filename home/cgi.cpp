#include "server.hpp"
#include <sys/wait.h>
#include <unistd.h>
#include <cstdlib>
#include <sstream>
#include <cstring>
#include <signal.h>
#include <sys/select.h>
#include <sys/time.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>

// CGI timeout in seconds
#define CGI_TIMEOUT 2

std::string int_to_string(int n)
{
    std::ostringstream ss;
    ss << n;
    return ss.str();
}
std::string parse_cgi_headers(const std::string &cgi_output)
{
    std::string response;
    size_t header_end = cgi_output.find("\r\n\r\n");
    bool has_proper_headers = false;

    if (header_end == std::string::npos)
    {
        header_end = cgi_output.find("\n\n");
        if (header_end != std::string::npos)
        {
            std::string headers_part = cgi_output.substr(0, header_end);
            std::string body_part = cgi_output.substr(header_end + 2);

            // Check if headers contain Content-Type
            if (headers_part.find("Content-Type") != std::string::npos ||
                headers_part.find("content-type") != std::string::npos)
            {
                has_proper_headers = true;
                // Normalize line endings
                for (size_t i = 0; i < headers_part.length(); ++i)
                {
                    if (headers_part[i] == '\n' && (i == 0 || headers_part[i - 1] != '\r'))
                    {
                        headers_part.insert(i, "\r");
                        ++i;
                    }
                }
                response = "HTTP/1.1 200 OK\r\n" + headers_part + "\r\n\r\n" + body_part;
            }
        }
    }
    else
    {
        std::string headers_part = cgi_output.substr(0, header_end);
        if (headers_part.find("Content-Type") != std::string::npos ||
            headers_part.find("content-type") != std::string::npos)
        {
            has_proper_headers = true;
            response = "HTTP/1.1 200 OK\r\n" + cgi_output;
        }
    }

    // If no proper headers found, treat entire output as body content
    if (!has_proper_headers || response.empty())
    {
        response = "HTTP/1.1 200 OK\r\n";
        response += "Content-Type: text/html\r\n";
        response += "Content-Length: " + int_to_string(cgi_output.length()) + "\r\n\r\n";
        response += cgi_output;
    }

    return response;
}
bool is_cgi_request(const std::string &path)
{
    return path.find(".cgi") != std::string::npos ||
           path.find(".py") != std::string::npos ||
           path.find(".php") != std::string::npos;
}

std::string normalize_cgi_path(const std::string &path)
{
    std::string normalized = path;
    while (!normalized.empty() && normalized[0] == '/')
    {
        normalized = normalized.substr(1);
    }
    return normalized;
}


bool ft_write_pipe(ChunkedClientInfo &client, int fd)
{
    std::cout << "====> ft_write_pipe: Writing to pipe fd=" << fd << std::endl;

    // Step 1: Write CGI headers once
    if (!client.cgi_headrs.empty() && !client.cgi_read_headers)
    {
        client.cgi_read_headers = true;
        ssize_t written = write(fd, client.cgi_headrs.c_str(), client.cgi_headrs.size());
        if (written == -1)
        {
            std::cerr << "Failed to write CGI headers: " << strerror(errno) << std::endl;
            return false;
        }
        std::cout << "Headers written: " << written << " bytes" << std::endl;
        return true; // Header written
    }

    // Step 2: Stream file content
    if (!client.filename.empty() && client.cgi_file_stream_in.is_open())
    {
        char buffer[BUFFER_SIZE];
        client.cgi_file_stream_in.read(buffer, BUFFER_SIZE);
        ssize_t bytes_read = client.cgi_file_stream_in.gcount();

        if (bytes_read > 0)
        {
            ssize_t written = write(fd, buffer, bytes_read);
            if (written == -1)
            {
                std::cerr << "Pipe write failed: " << strerror(errno) << std::endl;
                client.cgi_file_stream_in.close();
                return false;
            }

            if (written < bytes_read)
            {
                // Partial write - seek back to the unwritten part
                std::streamoff seek_back = bytes_read - written;
                client.cgi_file_stream_in.seekg(-seek_back, std::ios::cur);
                std::cout << "Partial write: " << written << "/" << bytes_read << " bytes, seeking back " << seek_back << std::endl;
            }
            else
            {
                std::cout << "Full write: " << written << " bytes" << std::endl;
            }
            return true;
        }
        else
        {
            std::cout << "CGI input file fully written.\n";
            client.cgi_file_stream_in.close();
            unlink(client.filename.c_str());
            return false;
        }
    }

    return false;
}

// Fix: Ensure proper pipe closure and error handling during fork
bool ft_create_env(ChunkedClientInfo &client, std::map<std::string, std::string> &headers)
{
    std::cout << "ft_create_env: Starting CGI process creation\n";
    std::cout << "**** CGI script path: " << client.request_obj.cgj_path << std::endl;
    std::cout <<"----------------------------------------------------------------------------------------\n";
    // Prepare environment variables
    client.request_obj.server_config = &client.request_obj.server;
    std::string script_path = client.request_obj.path;

    if (access(client.request_obj.cgj_path.c_str(), X_OK) != 0)
    {
        std::cerr << "Warning: Script is not executable: " << client.request_obj.cgj_path << std::endl;
        return false;
    }

    std::vector<std::string> env_strings;
    env_strings.push_back("REQUEST_METHOD=" + client.request_obj.mthod);
    env_strings.push_back("SERVER_PROTOCOL=HTTP/1.1");
    env_strings.push_back("GATEWAY_INTERFACE=CGI/1.1");
    env_strings.push_back("REQUEST_URI=" + client.request_obj.uri);
    env_strings.push_back("PATH_INFO=" + client.request_obj.uri);
    env_strings.push_back("SCRIPT_NAME=" + script_path);

    if (client.request_obj.server_config)
    {
        env_strings.push_back("SERVER_NAME=" + client.request_obj.server_config->server_name);
        env_strings.push_back("SERVER_PORT=" + int_to_string(client.request_obj.server_config->port));
    }

    if (client.request_obj.mthod == "POST")
    {
        env_strings.push_back("CONTENT_LENGTH=" + int_to_string(client.request_obj.info_body.length()));
        if (headers.count("Content-Type"))
            env_strings.push_back("CONTENT_TYPE=" + headers["Content-Type"]);
        else
            env_strings.push_back("CONTENT_TYPE=application/x-www-form-urlencoded");
    }

    std::vector<char *> envp;
    for (size_t i = 0; i < env_strings.size(); ++i)
        envp.push_back(const_cast<char *>(env_strings[i].c_str()));
    envp.push_back(NULL);

    client.cgi_pid = fork();

    if (client.cgi_pid == 0) // --- Child Process ---
    {
        // Redirect child's stdin and stdout
        dup2(client.cgi_stdin_read_fd, STDIN_FILENO);
        dup2(client.cgi_stdout_write_fd, 2);
        dup2(client.cgi_stdout_write_fd, STDOUT_FILENO);

        // Close all inherited FDs not needed by the child
        close(client.cgi_stdin_write_fd);  // parent's write end
        close(client.cgi_stdout_read_fd);  // parent's read end
        close(client.cgi_stdin_read_fd);   // already dup2'ed
        close(client.cgi_stdout_write_fd); // already dup2'ed

        // Optional: set working directory to the script's directory
        std::string script_dir = script_path.substr(0, script_path.find_last_of('/'));
        if (!script_dir.empty() && chdir(script_dir.c_str()) != 0)
        {
            std::cerr << "Failed to change directory: " << strerror(errno) << std::endl;
            exit(1);
        }

        // Prepare arguments
        std::string actual_script = script_path.substr(script_path.find_last_of('/') + 1);
        char *args[] = {
            const_cast<char *>(client.request_obj.cgj_path.c_str()), // argv[0]
            const_cast<char *>(actual_script.c_str()),               // argv[1]
            NULL};

        // Execute the CGI script
        execve(client.request_obj.cgj_path.c_str(), args, &envp[0]);
        return false;
        
    }
    else if (client.cgi_pid > 0) // --- Parent Process ---
    {
        // Close unused child ends in parent
        close(client.cgi_stdin_read_fd);   // only child needs this
        close(client.cgi_stdout_write_fd); // only child needs this

        return true;
    }
    else // fork failed
    {
        std::cerr << "fork failed: " << strerror(errno) << std::endl;
        return false;
    }
}
bool ft_read_pipe(ChunkedClientInfo &client, int &fd, int fd_socket)
{
 
    // Check CGI process state (zombie/timeout)
    if (client.cgi_pid > 0)
    {
        int status = 0;
        int res = waitpid(client.cgi_pid, &status, WNOHANG);
            if (res == -1)
        {
            std::cerr << "waitpid failed: " << strerror(errno) << std::endl;
            return false;
        }
        else if (res > 0)
        {
            // Process has exited
            if (WIFEXITED(status) && WEXITSTATUS(status) != 0)
            {
                std::cerr << "CGI exited with error code: " << WEXITSTATUS(status) << std::endl;
                
            }
            client.cgi_pid = -1;
        }
        else
        {
            // Still running — check timeout
            time_t current_time = time(NULL);
            if (current_time - client.last_cgi_active >= CGI_TIMEOUT)
            {
                std::cerr << "CGI script timeout — killing process" << std::endl;
                std::cout << "Killing CGI process: PID = " << client.cgi_pid << std::endl;
                std::cout << "time = " << current_time - client.last_cgi_active << std::endl;
                kill(client.cgi_pid, SIGKILL);
                client.cgi_pid = -1;

                std::string timeout_response =
                    "HTTP/1.1 504 Gateway Timeout\r\n"
                    "Content-Type: text/html\r\n"
                    "Connection: close\r\n\r\n"
                    "<h1>504 Gateway Timeout</h1>";
                send(fd_socket, timeout_response.c_str(), timeout_response.length(), MSG_NOSIGNAL);

                client.is_active = false;
                client.upload_state = 2;
                return false;
            }
        }
        if (res != 0)
        {
            // Read from pipe
            char buffer[BUFFER_SIZE];
            ssize_t bytes_read = read(fd, buffer, BUFFER_SIZE);
            if (bytes_read > 0)
            {
                client.cgi_headers_sent = true;
                std::string cgi_output(buffer, bytes_read);

                // Use the parsing function
                std::string response = parse_cgi_headers(cgi_output);

                ssize_t sent = send(client.fd_client_cgi, response.c_str(), response.length(), MSG_NOSIGNAL);

                if (sent == -1)
                {
                    std::cerr << "send to client failed: " << strerror(errno) << std::endl;
                    close(fd);
                    fd = -1;
                    client.is_active = false;
                    client.upload_state = 2;
                    return false;
                }
            }
            else if (bytes_read == 0)
            {
                std::cout << "[CGI PIPE] EOF reached — finished sending output." << std::endl;

                close(fd);
                fd = -1;
                client.is_active = false;
                client.upload_state = 2;
                return false; // Done
            }
            else
            {
                std::cerr << "read from CGI pipe failed: " << strerror(errno) << std::endl;
                close(fd);
                fd = -1;
                client.is_active = false;
                client.upload_state = 2;
                return false;
            }
        }
    }
    if (client.cgi_pid == -1)
        return false; // CGI process not running
    return true;      // Still running, wait for more data
}

// FIXED: Create pipes for each request, not static
bool handle_cgi_request(ChunkedClientInfo &client, int new_socket,
                        std::map<std::string, std::string> &headers,
                        std::map<int, ChunkedClientInfo> &clients)
{
    std::cout << "================== [handle_cgi_request] ==================" << std::endl;

    client.last_active = time(NULL);

    //Create pipes if not already created
    std::cout << "client.cgi_pipes_created: " << client.cgi_pipes_created << std::endl;
    if (!client.cgi_pipes_created)
    {
        client.last_cgi_active = time(NULL);
        client.cgi_pipes_created = true;
        client.cgi_pid = -1;
        client.cgi_headers_sent = false;

        int to_cgi_pipe[2];   // parent → child (stdin)
        int from_cgi_pipe[2]; // child → parent (stdout)

        if (pipe(to_cgi_pipe) == -1 || pipe(from_cgi_pipe) == -1)
        {
            std::cerr << "pipe creation failed: " << strerror(errno) << std::endl;
            std::string error_response =
                "HTTP/1.1 500 Internal Server Error\r\n"
                "Content-Type: text/html\r\n"
                "Connection: close\r\n\r\n"
                "<h1>500 Internal Server Error</h1>";
            send(new_socket, error_response.c_str(), error_response.length(), MSG_NOSIGNAL);
            return false;
        }
        // Assign pipe FDs to client
        client.cgi_stdin_read_fd = to_cgi_pipe[0];     // child reads from here (stdin)
        client.cgi_stdin_write_fd = to_cgi_pipe[1];    // parent writes here
        client.cgi_stdout_read_fd = from_cgi_pipe[0];  // parent reads from here (stdout)
        client.cgi_stdout_write_fd = from_cgi_pipe[1]; // child writes here

        // Set non-blocking
        fcntl(client.cgi_stdin_write_fd, F_SETFL, O_NONBLOCK);
        fcntl(client.cgi_stdout_read_fd, F_SETFL, O_NONBLOCK);

        // Register CGI pipes with epoll
        struct epoll_event ev;

        // Read CGI stdout from child → parent
        ev.events = EPOLLIN;
        ev.data.fd = client.cgi_stdout_read_fd;
        if (epoll_ctl(client.request_obj.epfd, EPOLL_CTL_ADD, client.cgi_stdout_read_fd, &ev) == -1)
        {
            std::cerr << "epoll_ctl: cgi_stdout_read_fd: " << strerror(errno) << std::endl;
            return false;
        }

        // Write CGI stdin from parent → child
        ev.events = EPOLLOUT;
        ev.data.fd = client.cgi_stdin_write_fd;
        if (epoll_ctl(client.request_obj.epfd, EPOLL_CTL_ADD, client.cgi_stdin_write_fd, &ev) == -1)
        {
            std::cerr << "epoll_ctl: cgi_stdin_write_fd: " << strerror(errno) << std::endl;
            return false;
        }

        // Save the original client socket if needed
        client.fd_client_cgi = new_socket;

        // Store client for both fds
        clients[client.cgi_stdout_read_fd] = client;
        clients[client.cgi_stdin_write_fd] = client;

        std::cout << "Pipes created:\n"
                  << "  stdin_write_fd (parent → CGI): " << client.cgi_stdin_write_fd << "\n"
                  << "  stdout_read_fd (CGI → parent): " << client.cgi_stdout_read_fd << "\n";
        return true; // CGI pipes ready, wait for epoll events
    }

    // Step 2: Fork and exec CGI process
    if (client.cgi_pid == -1)
    {
        std::cout << "[CGI] Creating CGI process..." << std::endl;

        if (ft_create_env(client, headers) == false)
        {
            std::cerr << "Failed to create CGI environment" << std::endl;
            return false;
        }
        clients[client.cgi_stdout_read_fd] = client;
        clients[client.cgi_stdin_write_fd] = client;
        return true; // Process created, waiting for epoll events
    }
    if (client.request_obj.mthod == "POST")
    {
        // Step 1: Open the file if not opened
        if (!client.cgi_opened)
        {
            client.cgi_opened = true;
            client.cgi_file_stream_in.open(client.filename.c_str(), std::ios::binary);
            std::cout << "===> Opening CGI file for reading: " << client.filename << std::endl;
            if (!client.cgi_file_stream_in.is_open())
            {
                std::cerr << "Failed to open CGI file for reading: " << strerror(errno) << std::endl;
                return false;
            }
        }

        // Step 2: Read from file and write to pipe
        if (client.cgi_file_stream_in)
        {
            if (!ft_write_pipe(client, client.cgi_stdin_write_fd))
            {
                std::cout << "Failed to write to CGI input pipe" << std::endl;
                return false;
            }
            return true; // Successfully wrote something, wait for next EPOLLOUT
        }

        return false; // No more data to write
    }

    // Nothing more to do until epoll triggers
    return false;
}

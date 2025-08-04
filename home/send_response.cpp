#include "server.hpp"

bool _response(std::string name_file, int fd, std::string header, ChunkedClientInfo &client)
{
    std::cout << "======================================= cout =============================" << std::endl;

    char buffer[BUFFER_SIZE];
    client.last_active = time(NULL);
    if (client.file_stream_in.read(buffer, BUFFER_SIZE) || client.file_stream_in.gcount() > 0)
    {
        size_t bytesRead = client.file_stream_in.gcount();
         //sendChunk(fd, buffer, bytesRead);
         send(fd, buffer, bytesRead, MSG_NOSIGNAL);
       // sendDataReliably(fd, buffer, bytesRead);
    }
     if (client.file_stream_in.eof())
    {
        std::cout << "End of file reached: " << name_file << std::endl;
        client.file_stream_in.close();
        client.is_active = false;
        if (client.upload_state == 3)
        {
            client.upload_state = 2; // Mark as done
        }
        return true; // finished reading file or file is empty
    }
    return(false); // still more data to read
    // else if (client.file_stream_in.bad())
    // {
    //     std::cerr << "Error reading file: " << name_file << std::endl;
    //     client.file_stream_in.close();
    //     client.is_active = false;
    //     return true; // error occurred
    // }
    // return false; // still more data to read
}
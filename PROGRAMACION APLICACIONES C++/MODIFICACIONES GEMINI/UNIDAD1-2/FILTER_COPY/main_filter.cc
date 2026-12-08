/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 07/12/2026
*/

#include "filter_copy.h"
#include <cstdlib>
#include <iostream>
#include <format>
#include <string>
#include <system_error>
#include <exception>

int protected_main(int argc, char* argv[]) {
    auto sigpipe_result = block_sigpipe();
    if(!sigpipe_result.has_value()) {
        std::cerr << std::format("filter_copy: {}\n", sigpipe_result.error().what());
        return EXIT_FAILURE;
    }

    auto args_result = parse_arguments(argc, argv);
    if(!args_result.has_value()) {
        switch(args_result.error()) {
            case ParseArgsErrors::unknown_option:
                std::cerr << "filter_copy: error: opcion desconocida.";
                break;
            case ParseArgsErrors::multiple_filter_options:
                std::cerr << "filter_copy: error: solo se admite una opcion de filtrado.";
                break;
            case ParseArgsErrors::too_many_arguments:
                std::cerr << "filter_copy: error: demasiados argumentos.";
                break;
            case ParseArgsErrors::missing_arguments:
                std::cerr << "filter_copy: error: falta ORIGEN o DESTINO.";
                break;
        }
        format_usage();
        return EXIT_FAILURE;
    }

    Options options = args_result.value();
    std::string src_path = options.src_path;
    if(!is_regular_file(src_path)) {
        std::cerr << std::format("filter_copy: error: el archivo '{}' no es un archivo regular.\n", src_path);
        return EXIT_FAILURE;
    }

    std::optional<std::string> command_path;
    if(options.filter != FilterType::NONE) {
        std::string cmd = get_filter_command(options.filter);
        command_path = find_command(cmd);
        if(!command_path.has_value()) {
            std::cerr << std::format("filter_copy: error: el comando '{}' no esta instalado.\n", cmd);
            return EXIT_FAILURE;
        }
    }

    std::string dest_path = options.dest_path;
    if(is_directory(dest_path)) {
        std::filesystem::path origen{src_path};
        std::filesystem::path destino{dest_path};
        destino /= origen.filename();
        dest_path = destino.string();
    }
    dest_path += get_filter_extension(options.filter);

    if(is_same_file(src_path, dest_path)) {
        std::cerr << "filter_copy: error: ORIGEN y DESTINO son el mismo archivo.\n";
        return EXIT_FAILURE;    
    }

    auto result = (options.filter != FilterType::NONE) ? copy_file_filtered(src_path, dest_path, *command_path) : copy_file(src_path, dest_path);
    if(!result.has_value()) {
        std::cerr << std::format("filter_copy: {}", result.error().what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("filter_copy: error inesperado ({}): {}", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("filter_copy: error inesperado {}", e.what());
    }
    return EXIT_FAILURE;
}
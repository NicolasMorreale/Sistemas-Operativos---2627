/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 04/12/2026
**/

#include "u12copy_prep.h"
#include <cstdlib> // EXIT_SUCCESS, EXIT_FAILURE
#include <iostream> // std::cerr
#include <exception> // std::exception
#include <filesystem> // std::filesystem::path
#include <format> // std::format
#include <optional> // std::optional
#include <string> // std::string
#include <system_error> // std::system_error


// Programa principal protegido

int protected_main(int argc, char* argv[]) {
    // 1. Bloquear SIGPIPE desde el principio.
    auto sigpipe_result = block_sigpipe();
    if(!sigpipe_result.has_value()) {
        std::cerr << std::format("copy: {}\n", sigpipe_result.error().what());
        return EXIT_FAILURE;
    }

    // 2. Analizar argumentos y opciones (-z, -j, -x).
    auto arguments_result = parse_arguments(argc, argv);
    if(!arguments_result.has_value()) {
        switch(arguments_result.error()) {
            case ParseArgsError::unknown_option:
                std::cerr << "copy: error: opcion desconocida.\n";
                break;
            case ParseArgsError::multiple_compression_options:
                std::cerr << "copy: error: solo se admite una opcion de compresion.\n";
                break;
            case ParseArgsError::too_many_arguments:
                std::cerr << "copy: error: demasiados argumentos.\n";
                break;
            case ParseArgsError::missing_arguments:
                std::cerr << "copy: error: se deben indicar los archivos ORIGEN y DESTINO.\n";
                break;
        }
        format_usage();
        return EXIT_FAILURE;
    }

    // 3. Si hay compresion, localizar el ejecutable en PATH antes de abrir archivos.
    Options options = arguments_result.value();
    std::optional<std::string> compression_path;
    if(options.compression != Options::CompressionType::NONE) {
        std::string command = get_compression_comand(options.compression);
        compression_path = find_command(command);
        if(!compression_path.has_value()) {
            std::cerr << std::format("copy: error: {} no esta instalado.\n", command);
            return EXIT_FAILURE;
        }
    }

    // 4. Construir la ruta final DESTINO (si es directorio + extension de compresion).
    std::string dest_path = options.dest_path;
    if(is_directory(dest_path)) {
        std::filesystem::path origen{options.src_path};
        std::filesystem::path destino{dest_path};
        destino /= origen.filename();
        dest_path = destino.string()
    }
    dest_path += get_compression_extension(options.compression);

    // 5. Evitar sobreescribir el archivo ORIGEN sobre el mismo
    if(is_same_file(options.src_path, options.dest_path)) {
        std::cerr << "copy: error: ORIGEN y DESTINO son el mismo archivo.\n";
        return EXIT_FAILURE;
    }

    // 6. Ejecutar la copia (directa o comprimida).
    auto result = (options.compression != Options::CompressionType::NONE) ? 
    copy_file_compressed(options.src_path, options.dest_path, *compression_path) : copy_file(options.src_path, options.dest_path);

    if(!result.has_value()) {
        std::cerr << std::format("copy: error: {}\n", result.error().what());
        return EXIT_FAILURE;
    }

    // Si se pasaron todas las comprobaciones de errores, retornamos exito.
    return EXIT_SUCCESS;
}


// Ejecucion del programa principal protegido.

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("copy: error inesperado ({}): {}\n", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("copy: error inesperado: {}\n", e.what());
    }
    return EXIT_FAILURE;
}



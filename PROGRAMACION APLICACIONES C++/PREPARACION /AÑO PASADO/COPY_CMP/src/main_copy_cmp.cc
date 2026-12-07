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

#include "copy_cmp.h"
#include <exception>

int protected_main(int argc, char* argv[]) {
    // PARTE 1
    if(!check_args(argc, argv)) {
        return EXIT_FAILURE;
    }

    const std::string src_path = argv[1];
    if(!is_reg_file(src_path)) {
        std::cerr << std::format("copy_cmp: error: '{}' no existe o no es un archivo regular.\n", src_path);
        return EXIT_FAILURE;
    }

    auto home = get_environment_variable("HOME");
    if(!home.has_value() || home->empty()) {
        std::cerr << "copy_cmp: error: la variable de entorno HOME no esta definida.\n";
        return EXIT_FAILURE;
    }

    const std::string dest_dir = *home + "/copy_cmp";
    if(!is_directory(dest_dir)) {
        std::cerr << std::format("copy_cmp: error: el directorio '{}' no existe.\n", dest_dir);
        return EXIT_FAILURE;
    }

    const std::string ref_path = dest_dir + "/cmp.ref";

    // 1.c : Si ~/copy_cmp/cmp.ref NO EXISTE -> Crearlo aplicando XOR 42 y terminar.
    // Usamos copy()
    if(!file_exists(ref_path)) {
        auto copy_result = copy(src_path, ref_path, false);
        if(!copy_result.has_value()) {
            std::cerr << std::format("copy_cmp: {}\n", copy_result.error().what());
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }

    // 1.d : Si ~/copy_cmp/cmp.ref EXISTE -> copy_cmp funcionara como servidor esperando SIGUSR1.
    // Usamos compare_with_ref()
    auto block_result = block_sigusr1();
    if(!block_result.has_value()) {
        std::cerr << std::format("copy_cmp: {}\n", block_result.error().what());
        return EXIT_FAILURE;
    }

    while(true) {
        auto sig_result = wait_for_sigusr1();
        if(!sig_result.has_value()) {
            std::cerr << std::format("copy_cmp: {}\n", sig_result.error().what());
            return EXIT_FAILURE;
        }

        // PARTE 2: Ejecutar pipe + fork + copy(stdout) + cmp e informar del resultado.
        auto cmp_result = compare_with_ref(src_path, ref_path);
        if(!cmp_result.has_value()) {
            std::cerr << std::format("copy_cmp: {}\n", cmp_result.error().what());
        }
    }
    return EXIT_SUCCESS;
}

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("copy_cmp: error inesperado ({}): {}\n", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("copy_cmp: error inesperado {}\n", e.what());
    }
    return EXIT_FAILURE;
}
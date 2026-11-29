// Лаба 4 (Linux, POSIX Threads). Запуск: ./lab4 [1|2|3] [опції]
//   1 - завдання 1 (перегони), 2 - завдання 2 (rate limiter, швидкодія), 3 - завдання 2, режим перевірки (--check)
//   без аргументів - меню
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

int task1_main(int argc, char** argv);
int task2_main(int argc, char** argv);

int main(int argc, char** argv) {
    int choice = 0, first_opt = 1;
    if (argc >= 2 && argv[1][0] >= '1' && argv[1][0] <= '3' && argv[1][1] == 0) { choice = argv[1][0] - '0'; first_opt = 2; }
    else {
        printf("1 - Завдання 1: перегони (лічильник)\n2 - Завдання 2: rate limiter, швидкодія\n"
               "3 - Завдання 2: rate limiter, перевірка коректності\nВибір: ");
        if (scanf("%d", &choice) != 1) return 1;
    }
    std::vector<char*> args;
    args.push_back(argv[0]);
    if (choice == 3) args.push_back(const_cast<char*>("--check"));
    for (int i = first_opt; i < argc; ++i) args.push_back(argv[i]);
    int n = (int)args.size();
    if (choice == 1) return task1_main(n, args.data());
    if (choice == 2 || choice == 3) return task2_main(n, args.data());
    fprintf(stderr, "Невідомий вибір\n");
    return 1;
}

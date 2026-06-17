#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <ctime>

struct Fat16Volume {
    uint16_t bytesPerSector = 0;
    uint8_t sectorsPerCluster = 0;
    uint16_t reservedSectorCount = 0;
    uint8_t numFATs = 0;
    uint16_t rootEntryCount = 0;
    uint16_t sectorsPerFAT = 0;
    uint32_t totalSectors = 0;
    uint32_t rootDirSectors = 0;
    uint32_t firstRootDirSector = 0;
    uint32_t firstDataSector = 0;
    uint32_t rootDirOffset = 0;
    uint32_t fatOffset = 0;
    uint32_t dataRegionOffset = 0;
    uint32_t clusterSize = 0;
    uint32_t totalClusters = 0;
};

std::vector<uint8_t> diskImage;
Fat16Volume volume;
std::string imagePath;

uint16_t read16(uint32_t offset) {
    return static_cast<uint16_t>(diskImage[offset]) |
           (static_cast<uint16_t>(diskImage[offset + 1]) << 8);
}

uint32_t read32(uint32_t offset) {
    return static_cast<uint32_t>(diskImage[offset]) |
           (static_cast<uint32_t>(diskImage[offset + 1]) << 8) |
           (static_cast<uint32_t>(diskImage[offset + 2]) << 16) |
           (static_cast<uint32_t>(diskImage[offset + 3]) << 24);
}

void write16(uint32_t offset, uint16_t value) {
    diskImage[offset] = static_cast<uint8_t>(value & 0xff);
    diskImage[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xff);
}

void write32(uint32_t offset, uint32_t value) {
    diskImage[offset] = static_cast<uint8_t>(value & 0xff);
    diskImage[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xff);
    diskImage[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xff);
    diskImage[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xff);
}

bool isEndOfChain(uint16_t cluster) {
    return cluster >= 0xFFF8u;
}

bool validateBootSector() {
    if (diskImage.size() < 512) {
        std::cerr << "Imagem muito pequena para ser FAT16.\n";
        return false;
    }
    if (read16(510) != 0xAA55) {
        std::cerr << "Assinatura de boot faltando: nao parece ser FAT16.\n";
        return false;
    }
    volume.bytesPerSector = read16(11);
    volume.sectorsPerCluster = diskImage[13];
    volume.reservedSectorCount = read16(14);
    volume.numFATs = diskImage[16];
    volume.rootEntryCount = read16(17);
    volume.sectorsPerFAT = read16(22);
    uint16_t totalSectors16 = read16(19);
    uint32_t totalSectors32 = read32(32);
    volume.totalSectors = totalSectors16 != 0 ? totalSectors16 : totalSectors32;

    if (volume.bytesPerSector == 0 || volume.sectorsPerCluster == 0 ||
        volume.reservedSectorCount == 0 || volume.numFATs == 0 ||
        volume.rootEntryCount == 0 || volume.sectorsPerFAT == 0 ||
        volume.totalSectors == 0) {
        std::cerr << "Boot sector com valores invalidos para FAT16.\n";
        return false;
    }

    volume.rootDirSectors = ((volume.rootEntryCount * 32u) + (volume.bytesPerSector - 1u)) / volume.bytesPerSector;
    volume.firstRootDirSector = volume.reservedSectorCount + (volume.numFATs * volume.sectorsPerFAT);
    volume.firstDataSector = volume.firstRootDirSector + volume.rootDirSectors;
    volume.fatOffset = static_cast<uint32_t>(volume.reservedSectorCount) * volume.bytesPerSector;
    volume.rootDirOffset = static_cast<uint32_t>(volume.firstRootDirSector) * volume.bytesPerSector;
    volume.dataRegionOffset = static_cast<uint32_t>(volume.firstDataSector) * volume.bytesPerSector;
    volume.clusterSize = static_cast<uint32_t>(volume.bytesPerSector) * volume.sectorsPerCluster;

    uint32_t dataSectors = (volume.totalSectors - volume.firstDataSector);
    volume.totalClusters = dataSectors / volume.sectorsPerCluster;
    if (volume.totalClusters < 2) {
        std::cerr << "Imagem FAT16 com area de dados invalida.\n";
        return false;
    }
    return true;
}

std::string normalizeName(const std::string& text) {
    std::string result;
    for (char c : text) {
        if (c == '.') {
            result.push_back('.');
        } else if (std::isalnum(static_cast<unsigned char>(c)) || std::strchr("$%'-_@~`!(){}^#&", c)) {
            result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        }
    }
    return result;
}

bool parseFatName(const std::string& input, std::array<char, 11>& output) {
    std::string text = normalizeName(input);
    size_t dotPos = text.find('.');
    std::string name;
    std::string ext;
    if (dotPos == std::string::npos) {
        name = text;
    } else {
        name = text.substr(0, dotPos);
        ext = text.substr(dotPos + 1);
        if (text.find('.', dotPos + 1) != std::string::npos) {
            return false;
        }
    }
    if (name.empty() || name.size() > 8 || ext.size() > 3) {
        return false;
    }
    output.fill(' ');
    for (size_t i = 0; i < name.size(); ++i) {
        output[i] = name[i];
    }
    for (size_t i = 0; i < ext.size(); ++i) {
        output[8 + i] = ext[i];
    }
    return true;
}

std::string fatNameFromEntry(uint32_t entryOffset) {
    std::string name;
    for (int i = 0; i < 8; ++i) {
        char c = static_cast<char>(diskImage[entryOffset + i]);
        if (c == ' ') continue;
        name.push_back(c);
    }
    std::string ext;
    for (int i = 0; i < 3; ++i) {
        char c = static_cast<char>(diskImage[entryOffset + 8 + i]);
        if (c == ' ') continue;
        ext.push_back(c);
    }
    if (!ext.empty()) {
        return name + "." + ext;
    }
    return name;
}

bool isVolumeLabel(uint32_t entryOffset) {
    uint8_t attributes = diskImage[entryOffset + 11];
    return (attributes & 0x08u) != 0u;
}

bool isLongFileNameEntry(uint32_t entryOffset) {
    uint8_t attributes = diskImage[entryOffset + 11];
    return attributes == 0x0Fu;
}

uint16_t getEntryStartCluster(uint32_t entryOffset) {
    return read16(entryOffset + 26);
}

uint32_t getEntryFileSize(uint32_t entryOffset) {
    return read32(entryOffset + 28);
}

uint16_t getFatEntry(uint16_t cluster) {
    uint32_t offset = volume.fatOffset + (cluster * 2u);
    return read16(offset);
}

void setFatEntry(uint16_t cluster, uint16_t value) {
    uint32_t primaryOffset = volume.fatOffset + (cluster * 2u);
    for (uint8_t fat = 0; fat < volume.numFATs; ++fat) {
        uint32_t fatOffset = primaryOffset + static_cast<uint32_t>(fat) * volume.sectorsPerFAT * volume.bytesPerSector;
        write16(fatOffset, value);
    }
}

uint32_t clusterToOffset(uint16_t cluster) {
    uint32_t firstSector = volume.firstDataSector + (static_cast<uint32_t>(cluster - 2) * volume.sectorsPerCluster);
    return firstSector * volume.bytesPerSector;
}

bool findRootEntryByName(const std::string& name, uint32_t& entryOffset) {
    std::array<char, 11> searchName;
    if (!parseFatName(name, searchName)) {
        return false;
    }
    for (uint32_t entry = 0; entry < volume.rootEntryCount; ++entry) {
        uint32_t offset = volume.rootDirOffset + entry * 32;
        uint8_t firstByte = diskImage[offset];
        if (firstByte == 0x00u) {
            break;
        }
        if (firstByte == 0xE5u) {
            continue;
        }
        if (isLongFileNameEntry(offset) || isVolumeLabel(offset)) {
            continue;
        }
        bool equal = true;
        for (int i = 0; i < 11; ++i) {
            if (diskImage[offset + i] != static_cast<uint8_t>(searchName[i])) {
                equal = false;
                break;
            }
        }
        if (equal) {
            entryOffset = offset;
            return true;
        }
    }
    return false;
}

void printTimestamp(uint16_t date, uint16_t time) {
    if (date == 0 && time == 0) {
        std::cout << "N/A";
        return;
    }
    uint16_t day = date & 0x1F;
    uint16_t month = (date >> 5) & 0x0F;
    uint16_t year = ((date >> 9) & 0x7F) + 1980;
    uint16_t second = (time & 0x1F) * 2;
    uint16_t minute = (time >> 5) & 0x3F;
    uint16_t hour = (time >> 11) & 0x1F;
    std::cout << std::setfill('0') << std::setw(2) << day << "/"
              << std::setw(2) << month << "/"
              << std::setw(4) << year << " "
              << std::setw(2) << hour << ":"
              << std::setw(2) << minute << ":"
              << std::setw(2) << second << std::setfill(' ');
}

void listRootDirectory() {
    std::cout << "\nArquivos no diretorio raiz:\n";
    std::cout << std::left << std::setw(20) << "NOME" << std::right << std::setw(10) << "TAMANHO" << "\n";
    std::cout << std::string(30, '-') << "\n";
    for (uint32_t entry = 0; entry < volume.rootEntryCount; ++entry) {
        uint32_t offset = volume.rootDirOffset + entry * 32;
        uint8_t firstByte = diskImage[offset];
        if (firstByte == 0x00u) {
            break;
        }
        if (firstByte == 0xE5u) {
            continue;
        }
        if (isLongFileNameEntry(offset) || isVolumeLabel(offset)) {
            continue;
        }
        std::string filename = fatNameFromEntry(offset);
        uint32_t fileSize = getEntryFileSize(offset);
        std::cout << std::left << std::setw(20) << filename << std::right << std::setw(10) << fileSize << "\n";
    }
}

void showFileContent() {
    std::cout << "Digite o nome do arquivo (8.3): ";
    std::string name;
    std::getline(std::cin, name);
    if (name.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    uint32_t entryOffset;
    if (!findRootEntryByName(name, entryOffset)) {
        std::cout << "Arquivo nao encontrado.\n";
        return;
    }
    uint32_t fileSize = getEntryFileSize(entryOffset);
    uint16_t cluster = getEntryStartCluster(entryOffset);
    if (fileSize == 0) {
        std::cout << "Arquivo vazio.\n";
        return;
    }
    std::cout << "\nConteudo do arquivo:\n";
    uint32_t remaining = fileSize;
    while (remaining > 0 && cluster >= 2 && !isEndOfChain(cluster)) {
        uint32_t offset = clusterToOffset(cluster);
        uint32_t toRead = std::min<uint32_t>(remaining, volume.clusterSize);
        for (uint32_t i = 0; i < toRead; ++i) {
            std::cout << static_cast<char>(diskImage[offset + i]);
        }
        remaining -= toRead;
        cluster = getFatEntry(cluster);
    }
    std::cout << "\n";
}

void showAttributes() {
    std::cout << "Digite o nome do arquivo (8.3): ";
    std::string name;
    std::getline(std::cin, name);
    if (name.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    uint32_t entryOffset;
    if (!findRootEntryByName(name, entryOffset)) {
        std::cout << "Arquivo nao encontrado.\n";
        return;
    }
    uint8_t attributes = diskImage[entryOffset + 11];
    uint16_t createTime = read16(entryOffset + 14);
    uint16_t createDate = read16(entryOffset + 16);
    uint16_t lastWriteTime = read16(entryOffset + 22);
    uint16_t lastWriteDate = read16(entryOffset + 24);

    std::cout << "\nAtributos do arquivo: " << fatNameFromEntry(entryOffset) << "\n";
    std::cout << "Criacao: ";
    printTimestamp(createDate, createTime);
    std::cout << "\nUltima modificacao: ";
    printTimestamp(lastWriteDate, lastWriteTime);
    std::cout << "\nSomente leitura: " << ((attributes & 0x01u) ? "SIM" : "NAO");
    std::cout << "\nOculto: " << ((attributes & 0x02u) ? "SIM" : "NAO");
    std::cout << "\nSistema: " << ((attributes & 0x04u) ? "SIM" : "NAO");
    std::cout << "\n";
}

bool findFreeRootEntry(uint32_t& entryOffset) {
    for (uint32_t entry = 0; entry < volume.rootEntryCount; ++entry) {
        uint32_t offset = volume.rootDirOffset + entry * 32;
        uint8_t firstByte = diskImage[offset];
        if (firstByte == 0x00u || firstByte == 0xE5u) {
            entryOffset = offset;
            return true;
        }
    }
    return false;
}

bool findFreeClusters(uint32_t needed, std::vector<uint16_t>& clusters) {
    clusters.clear();
    for (uint16_t cluster = 2; cluster <= volume.totalClusters + 1; ++cluster) {
        if (getFatEntry(cluster) == 0x0000u) {
            clusters.push_back(cluster);
            if (clusters.size() == needed) {
                return true;
            }
        }
    }
    return false;
}

uint16_t allocateChain(const std::vector<uint16_t>& clusters) {
    if (clusters.empty()) {
        return 0;
    }
    for (size_t i = 0; i < clusters.size(); ++i) {
        uint16_t current = clusters[i];
        uint16_t value = (i + 1 < clusters.size()) ? clusters[i + 1] : 0xFFFFu;
        setFatEntry(current, value);
    }
    return clusters[0];
}

uint16_t packFatTime(const std::tm& time) {
    uint16_t hours = static_cast<uint16_t>(time.tm_hour);
    uint16_t minutes = static_cast<uint16_t>(time.tm_min);
    uint16_t seconds = static_cast<uint16_t>(time.tm_sec / 2);
    return static_cast<uint16_t>((hours << 11) | (minutes << 5) | seconds);
}

uint16_t packFatDate(const std::tm& time) {
    uint16_t year = static_cast<uint16_t>(time.tm_year + 1900);
    if (year < 1980) {
        year = 1980;
    }
    uint16_t month = static_cast<uint16_t>(time.tm_mon + 1);
    uint16_t day = static_cast<uint16_t>(time.tm_mday);
    return static_cast<uint16_t>(((year - 1980) << 9) | (month << 5) | day);
}

bool saveImage() {
    std::ofstream output(imagePath, std::ios::binary | std::ios::trunc);
    if (!output) {
        std::cerr << "Nao foi possivel salvar a imagem.\n";
        return false;
    }
    output.write(reinterpret_cast<const char*>(diskImage.data()), static_cast<std::streamsize>(diskImage.size()));
    return output.good();
}

void createNewFile() {
    std::cout << "Caminho do arquivo externo: ";
    std::string externalPath;
    std::getline(std::cin, externalPath);
    if (externalPath.empty()) {
        std::cout << "Caminho invalido.\n";
        return;
    }
    std::ifstream external(externalPath, std::ios::binary);
    if (!external) {
        std::cout << "Nao foi possivel abrir o arquivo externo.\n";
        return;
    }
    std::vector<uint8_t> externalData((std::istreambuf_iterator<char>(external)), std::istreambuf_iterator<char>());
    external.close();

    std::cout << "Nome para o arquivo na imagem (8.3): ";
    std::string targetName;
    std::getline(std::cin, targetName);
    if (targetName.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    uint32_t existingOffset;
    if (findRootEntryByName(targetName, existingOffset)) {
        std::cout << "Ja existe um arquivo com esse nome.\n";
        return;
    }
    std::array<char, 11> fatName;
    if (!parseFatName(targetName, fatName)) {
        std::cout << "Nome nao esta no formato valido 8.3.\n";
        return;
    }

    uint32_t freeRootOffset;
    if (!findFreeRootEntry(freeRootOffset)) {
        std::cout << "Diretorio raiz sem entradas livres.\n";
        return;
    }
    uint32_t fileSize = static_cast<uint32_t>(externalData.size());
    uint32_t clustersNeeded = 0;
    if (fileSize > 0) {
        clustersNeeded = (fileSize + volume.clusterSize - 1u) / volume.clusterSize;
    }
    std::vector<uint16_t> freeClusters;
    if (clustersNeeded > 0 && !findFreeClusters(clustersNeeded, freeClusters)) {
        std::cout << "Espaco insuficiente na imagem.\n";
        return;
    }
    uint16_t firstCluster = allocateChain(freeClusters);

    if (fileSize > 0) {
        uint32_t remaining = fileSize;
        for (size_t i = 0; i < freeClusters.size(); ++i) {
            uint32_t offset = clusterToOffset(freeClusters[i]);
            uint32_t toWrite = std::min<uint32_t>(remaining, volume.clusterSize);
            std::copy(externalData.begin() + (i * volume.clusterSize), externalData.begin() + (i * volume.clusterSize + toWrite), diskImage.begin() + offset);
            if (toWrite < volume.clusterSize) {
                std::fill(diskImage.begin() + offset + toWrite, diskImage.begin() + offset + volume.clusterSize, 0);
            }
            remaining -= toWrite;
        }
    }

    std::time_t now = std::time(nullptr);
    std::tm localTime = *std::localtime(&now);
    uint16_t createTime = packFatTime(localTime);
    uint16_t createDate = packFatDate(localTime);
    uint16_t lastWriteTime = createTime;
    uint16_t lastWriteDate = createDate;

    std::fill(diskImage.begin() + freeRootOffset, diskImage.begin() + freeRootOffset + 32, 0);
    for (int i = 0; i < 11; ++i) {
        diskImage[freeRootOffset + i] = static_cast<uint8_t>(fatName[i]);
    }
    diskImage[freeRootOffset + 11] = 0x20; // Arquivo normal
    write16(freeRootOffset + 14, createTime);
    write16(freeRootOffset + 16, createDate);
    write16(freeRootOffset + 18, createDate); // last access date
    write16(freeRootOffset + 22, lastWriteTime);
    write16(freeRootOffset + 24, lastWriteDate);
    write16(freeRootOffset + 26, firstCluster);
    write32(freeRootOffset + 28, fileSize);

    if (!saveImage()) {
        std::cout << "Falha ao salvar imagem apos criacao.\n";
        return;
    }
    std::cout << "Arquivo criado com sucesso.\n";
}

void removeFile() {
    std::cout << "Digite o nome do arquivo para apagar (8.3): ";
    std::string name;
    std::getline(std::cin, name);
    if (name.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    uint32_t entryOffset;
    if (!findRootEntryByName(name, entryOffset)) {
        std::cout << "Arquivo nao encontrado.\n";
        return;
    }
    uint16_t cluster = getEntryStartCluster(entryOffset);
    while (cluster >= 2 && !isEndOfChain(cluster)) {
        uint16_t nextCluster = getFatEntry(cluster);
        setFatEntry(cluster, 0x0000u);
        if (isEndOfChain(nextCluster)) {
            break;
        }
        cluster = nextCluster;
    }
    diskImage[entryOffset] = 0xE5u;
    if (!saveImage()) {
        std::cout << "Falha ao salvar imagem apos remocao.\n";
        return;
    }
    std::cout << "Arquivo removido com sucesso.\n";
}

void renameFile() {
    std::cout << "Digite o nome atual do arquivo (8.3): ";
    std::string currentName;
    std::getline(std::cin, currentName);
    if (currentName.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    uint32_t entryOffset;
    if (!findRootEntryByName(currentName, entryOffset)) {
        std::cout << "Arquivo nao encontrado.\n";
        return;
    }
    std::cout << "Digite o novo nome (8.3): ";
    std::string newName;
    std::getline(std::cin, newName);
    if (newName.empty()) {
        std::cout << "Nome invalido.\n";
        return;
    }
    std::array<char, 11> newFatName;
    if (!parseFatName(newName, newFatName)) {
        std::cout << "Novo nome nao esta no formato valido 8.3.\n";
        return;
    }
    uint32_t collisionOffset;
    if (findRootEntryByName(newName, collisionOffset)) {
        std::cout << "Ja existe um arquivo com esse nome.\n";
        return;
    }
    for (int i = 0; i < 11; ++i) {
        diskImage[entryOffset + i] = static_cast<uint8_t>(newFatName[i]);
    }
    if (!saveImage()) {
        std::cout << "Falha ao salvar imagem apos renomear.\n";
        return;
    }
    std::cout << "Arquivo renomeado com sucesso.\n";
}

void showMenu() {
    std::cout << "\n=== Gerenciador FAT16 ===\n";
    std::cout << "1. Listar arquivos do diretorio raiz\n";
    std::cout << "2. Exibir conteudo de um arquivo\n";
    std::cout << "3. Mostrar atributos de um arquivo\n";
    std::cout << "4. Renomear arquivo\n";
    std::cout << "5. Inserir novo arquivo\n";
    std::cout << "6. Remover arquivo\n";
    std::cout << "7. Sair\n";
    std::cout << "Escolha uma opcao: ";
}

bool loadImage(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Nao foi possivel abrir a imagem FAT16.\n";
        return false;
    }
    std::streamsize size = file.tellg();
    if (size <= 0) {
        std::cerr << "Imagem vazia ou invalida.\n";
        return false;
    }
    diskImage.resize(static_cast<size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(diskImage.data()), size)) {
        std::cerr << "Falha ao ler a imagem.\n";
        return false;
    }
    imagePath = path;
    return validateBootSector();
}

int main() {
    std::cout << "Informe o caminho da imagem FAT16: ";
    std::string path;
    std::getline(std::cin, path);
    if (path.empty()) {
        std::cerr << "Caminho de imagem nao informado.\n";
        return 1;
    }
    if (!loadImage(path)) {
        return 1;
    }
    while (true) {
        showMenu();
        std::string option;
        std::getline(std::cin, option);
        if (option == "1") {
            listRootDirectory();
        } else if (option == "2") {
            showFileContent();
        } else if (option == "3") {
            showAttributes();
        } else if (option == "4") {
            renameFile();
        } else if (option == "5") {
            createNewFile();
        } else if (option == "6") {
            removeFile();
        } else if (option == "7") {
            std::cout << "Saindo...\n";
            break;
        } else {
            std::cout << "Opcao invalida. Tente novamente.\n";
        }
    }
    return 0;
}

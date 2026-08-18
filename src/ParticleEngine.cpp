#include <SFML/Graphics.hpp>
#include <SFML/Graphics/Color.hpp>
#include <SFML/Graphics/PrimitiveType.hpp>
#include <SFML/Graphics/RenderStates.hpp>
#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/Graphics/VertexBuffer.hpp>
#include <SFML/System/Angle.hpp>
#include "ParticleEngine.hpp"
#include <vector>
#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <filesystem>


struct ParticleEngine::Impl {
    // Performance affecting parameters
    static constexpr int particleCount{30000};
    static constexpr float radius{1.5f};
    static constexpr float speed{30.f};
    sf::Color color{sf::Color::White};
    // GPU Vectors
    const int vertexCount{particleCount * 6};
    std::vector<sf::Vertex> vertices;
    sf::VertexBuffer vertexBuffer{sf::PrimitiveType::Triangles, sf::VertexBuffer::Usage::Stream};
    // Circle texture as a .png
    sf::Texture circleTexture;
    std::filesystem::path PNGPath{"assets/circle.png"};

    std::vector<float> posX;
    std::vector<float> posY;
    std::vector<float> dirX;
    std::vector<float> dirY;

    // Index based linked list for spatial grid
    std::vector<int> gridHeads{};
    std::vector<int> nextParticle{};
    int columns{};
    int rows{};
    float cellSize{};

    // INITIALIZATION OF CIRCLES AND TEXTURE
    bool initTexture(const std::filesystem::path &fileName, sf::Texture &circleTexture) {
        return circleTexture.loadFromFile(fileName);
    }

    void initializeCircles(int windowHeight, int windowWidth, const sf::Texture& texture) {
        posX.resize(particleCount);
        posY.resize(particleCount);
        dirX.resize(particleCount);
        dirY.resize(particleCount);

        vertices.resize(vertexCount);
        if (!vertexBuffer.create(vertexCount)) {throw std::runtime_error("Failed to create Vertex Buffer");} // Allocate GPU memory


        // Grid variables:
        cellSize = radius * 2.1f; // 2.1 instead of 2.0 to make it a little bigger than a circle itself.
        columns = static_cast<int>(std::ceil(windowWidth / cellSize));
        rows = static_cast<int>(std::ceil(windowHeight / cellSize));
        gridHeads.resize(columns * rows, -1);
        nextParticle.resize(particleCount, -1);

        // Texture corners
        sf::Vector2f texSize(texture.getSize());
        sf::Vector2f topLeft(0.f, 0.f);
        sf::Vector2f topRight(texSize.x, 0.f);
        sf::Vector2f bottomRight(texSize.x, texSize.y);
        sf::Vector2f bottomLeft(0.f, texSize.y);

        // Used for deterministic randomness. Makes benchmarks consistent across runs.
        std::mt19937 gen(67);

        std::uniform_real_distribution<float> xDist(radius, windowWidth - radius);
        std::uniform_real_distribution<float> yDist(radius, windowHeight - radius);

        std::uniform_real_distribution<float> angleDist(0.f, 360.f);

        for (size_t i{}; i < particleCount; i++) {
            sf::Angle angle = sf::degrees(angleDist(gen));
            dirX[i] = std::cos(angle.asRadians()) * speed;
            dirY[i] = std::sin(angle.asRadians()) * speed;

            float startX = xDist(gen);
            float startY = yDist(gen);

            posX[i] = startX;
            posY[i] = startY;

            // Map texture coordinates:
            size_t v = i * 6;

            // Triangle 1:
            vertices[v + 0].texCoords = topLeft;
            vertices[v + 1].texCoords = topRight;
            vertices[v + 2].texCoords = bottomRight;

            // Triangle 2:
            vertices[v + 3].texCoords = bottomRight;
            vertices[v + 4].texCoords = bottomLeft;
            vertices[v + 5].texCoords = topLeft;

            for (size_t j{0}; j < 6; ++j) {
                vertices[v + j].color = color;
            }
        }
    }

    // SPATIAL GRID IMPLEMENTATION
    inline int getCellIndex(float x, float y) const {
        int column = static_cast<int>(x / cellSize);
        int row = static_cast<int>(y / cellSize);

        // Particles CAN go over the boundaries, so return them to the screen if they are.
        column = std::max(0, std::min(column, columns - 1));
        row = std::max(0, std::min(row, rows - 1));

        // Return the index
        return (row * columns) + column;
    }

    void buildGrid(int circleAmount) {
        // -1 means there is no particle
        std::fill(gridHeads.begin(), gridHeads.end(), -1);

        for (size_t i{}; i < particleCount; ++i) {
            int cellIndex = getCellIndex(posX[i], posY[i]);
            // Point this particles next to whatever was at the head
            nextParticle[i] = gridHeads[cellIndex];
            gridHeads[cellIndex] = i;
        }
    }

    // COLLISION AND MOVEMENT
    void moveCircle(float dt, size_t i) {
        posX[i] += dirX[i] * dt;
        posY[i] += dirY[i] * dt;
    }

    inline void handleParticleCollision(int i, int j, float radiusSum, float radiusSumSquared) {
        float dx = posX[j] - posX[i];
        float dy = posY[j] - posY[i];
        float dSquared = (dx * dx) + (dy * dy);

        if (dSquared < radiusSumSquared && dSquared > 0.00001f) {
            float distance = std::sqrt(dSquared);
            float nx = dx / distance;
            float ny = dy / distance;
            float overlap = radiusSum - distance;

            // Shift particles to prevent sticking
            posX[i] -= nx * (overlap * 0.5f);
            posY[i] -= ny * (overlap * 0.5f);
            posX[j] += nx * (overlap * 0.5f);
            posY[j] += ny * (overlap * 0.5f);

            // Calculate bounce vectors
            float dot_i = (dirX[i] * nx) + (dirY[i] * ny);
            float dot_j = (dirX[j] * nx) + (dirY[j] * ny);

            dirX[i] -= 2.f * dot_i * nx;
            dirY[i] -= 2.f * dot_i * ny;
            dirX[j] -= 2.f * dot_j * nx;
            dirY[j] -= 2.f * dot_j * ny;
        }
    }

    // Helper for handleCollisionsWithSpatialGrid()
    inline void handleCellCollision(int i, int head, float radiusSum, float radiusSumSquared) {
        int j = head;
        while (j != -1) {
            handleParticleCollision(i, j, radiusSum, radiusSumSquared);
            j = nextParticle[j];
        }
    }

    void handleCollisionsWithSpatialGrid() {
        static constexpr float radiusSum = radius + radius;
        static constexpr float radiusSumSquared = radiusSum * radiusSum;

        // Neighbor offsets (E, SW, S, SE)
        constexpr std::array<std::pair<int, int>, 4> offsets {{
            {1,0}, {-1, 1}, {0, 1}, {1, 1}
        }};

        for (size_t y{}; y < rows; ++y) {
            for (size_t x{}; x < columns; ++x) {
                const int cell = y * columns + x;
                int current_i{gridHeads[cell]};

                if (current_i == -1) continue;

                std::array<int, 4> neighborHeads;
                int neighborCount{0};
                for (const auto& [dx, dy] : offsets) {
                    int nx = x + dx;
                    int ny = y + dy;
                    if (nx >= 0 && nx < columns && ny < rows) {
                        neighborHeads[neighborCount++] = gridHeads[ny * columns + nx];
                    }
                }

                while (current_i != -1) {
                    // Same sell collisions
                    handleCellCollision(current_i, nextParticle[current_i], radiusSum, radiusSumSquared);

                    // Neighbor cell collisions
                    for (int n{}; n < neighborCount; ++n) {
                        handleCellCollision(current_i, neighborHeads[n], radiusSum, radiusSumSquared);
                    }
                    current_i = nextParticle[current_i];
                }
            }
        }
    }

    void handleWallCollision(int windowHeight, int windowWidth, size_t i) {
        if (posX[i] - radius < 0.f) {
            posX[i] = radius;
            dirX[i] *= -1.f;
        } else if (posX[i] + radius > windowWidth) {
            posX[i] = windowWidth - radius;
            dirX[i] *= -1.f;
        }

        // Y axis:
        if (posY[i] - radius < 0.f) {
            posY[i] = radius;
            dirY[i] *= -1.f;
        } else if (posY[i] + radius > windowHeight) {
            posY[i] = windowHeight - radius;
            dirY[i] *= -1.f;
        }
    }

    // GRAPHICS SYNC AND RENDERING
    void syncGraphics() {
        for (size_t i{}; i < particleCount; i++) {
            size_t v = i * 6;
            float left = posX[i] - radius;
            float right = posX[i] + radius;
            float top = posY[i] - radius;
            float bottom = posY[i] + radius;

            vertices[v + 0].position = {left, top};
            vertices[v + 1].position = {right, top};
            vertices[v + 2].position = {right, bottom};
            vertices[v + 3].position = {right, bottom};
            vertices[v + 4].position = {left, bottom};
            vertices[v + 5].position = {left, top};
        }
        (void)vertexBuffer.update(vertices.data()); // (void) to tell the coimpiler we are intentionally ignoring the return bool
    }

    void drawParticles(sf::RenderWindow &window) {
        sf::RenderStates renderStates;
        renderStates.texture = &circleTexture;
        window.draw(vertexBuffer, renderStates);
    }

    void CircleLoop(int windowHeight, int windowWidth, float dt) {
        // Simplify CircleLoop (reduce needless particle getting from the spatial grid to improve cache locality)
        for (size_t i{}; i < particleCount; i++) {
            moveCircle(dt, i);
            handleWallCollision(windowHeight, windowWidth, i);
        }
        buildGrid(particleCount);
        handleCollisionsWithSpatialGrid();
        syncGraphics();
    }
};

ParticleEngine::ParticleEngine(int windowHeight, int windowWidth)
    : pImpl{std::make_unique<Impl>()}
{
    if (!pImpl->initTexture(pImpl->PNGPath, pImpl->circleTexture)) {throw std::runtime_error("Circle image not found");}
    pImpl->initializeCircles(windowHeight, windowWidth, pImpl->circleTexture);
}

ParticleEngine::~ParticleEngine() = default;

ParticleEngine::ParticleEngine(ParticleEngine&& move) noexcept = default;

ParticleEngine& ParticleEngine::operator=(ParticleEngine&& move) noexcept = default;

void ParticleEngine::CircleLoop(int windowHeight, int windowWidth, float dt) {
    pImpl->CircleLoop(windowHeight, windowWidth, dt);
}


void ParticleEngine::drawParticles(sf::RenderWindow &window) {
    pImpl->drawParticles(window);
}


#include <iostream>
using namespace std;

class WeightedGraph
{
private:
    int vertices;
    int matrix[10][10];

public:

    WeightedGraph(int v)
    {
        vertices = v;

        for (int i = 0; i < vertices; i++)
        {
            for (int j = 0; j < vertices; j++)
            {
                matrix[i][j] = 0;
            }
        }
    }

    void addEdge(int source, int destination, int weight)
    {
        matrix[source][destination] = weight;
        matrix[destination][source] = weight;
    }

    void display()
    {
        cout << "\nAdjacency Matrix:\n";

        for (int i = 0; i < vertices; i++)
        {
            for (int j = 0; j < vertices; j++)
            {
                cout << matrix[i][j] << "\t";
            }

            cout << endl;
        }
    }
};

int main()
{
    WeightedGraph graph(4);

    graph.addEdge(0, 1, 5);
    graph.addEdge(0, 2, 3);
    graph.addEdge(1, 2, 2);
    graph.addEdge(1, 3, 7);
    graph.addEdge(2, 3, 4);

    graph.display();

    return 0;
}

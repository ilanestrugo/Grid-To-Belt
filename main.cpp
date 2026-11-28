//
//  main.cpp
//  Sorting code (Simulation and algorithm)
//
//  Created by Tal Raviv on 19/02/2024.
//
//  R1 release (FLEX-D-26-00473), based on the 2025-03-27 version:
//  - destinations are drawn by a portable integer sampler (identical on every compiler);
//  - departures are counted at the reserved discharge step (input step + flow time);
//  - "# movements" counts non-wait transitions;
//  - optional --audit, --weights and --step_timing.
//


#include <iostream>
#include <fstream>
#include <filesystem>
#include <string>
#include <vector>
#include <chrono>
#include <limits>
#include <list>
#include <tuple>
#include <random>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <map>
#include <sstream>
#include <stdexcept>
#include "argparse.hpp"

const char* SIM_VERSION = "g2b-r1";

// Portable destination sampler.
// std::uniform_int_distribution and std::discrete_distribution are implemented differently
// by each standard library, so the same seed gives different destinations on different compilers.
// Here only the raw 32-bit output of std::mt19937 is used (fully specified by the C++ standard).
// One draw per admitted item: position = floor(draw * W / 2^32), then the cumulative integer
// weights select the destination. All profiles consume the same draws (common random numbers).
// The bias relative to exact proportions is at most W / 2^32 per destination.
int draw_destination(std::mt19937& gen, const std::vector<int>& weights, int total_weight) {
    const uint64_t draw = static_cast<uint64_t>(gen()) & 0xFFFFFFFFull;
    int position = static_cast<int>((draw * static_cast<uint64_t>(total_weight)) >> 32);
    int dest = 0;
    while (position >= weights[dest]) {
        position -= weights[dest];
        dest++;
    }
    return dest;
}

// Named demand profiles for eight belts, as integer weights with the proportions of the
// 2025 version ("discreteG": side-to-center gap G%; "rev": reversed within each half; "mid": repeated half).
std::vector<int> profile_weights(const std::string& name, int num_dests) {
    static const std::map<std::string, std::vector<int>> halves = {
        {"discrete5",  {20, 21, 22, 23}},
        {"discrete10", {10, 11, 12, 13}},
        {"discrete15", {20, 23, 26, 29}},
        {"discrete20", { 5,  6,  7,  8}},
        {"discrete25", { 4,  5,  6,  7}},
    };
    if (name == "uniform")
        return std::vector<int>(num_dests, 1);
    std::string base = name;
    std::string variant = "";
    for (const std::string suffix : {"rev", "mid"}) {
        if (base.size() > suffix.size() && base.compare(base.size() - suffix.size(), suffix.size(), suffix) == 0) {
            variant = suffix;
            base = base.substr(0, base.size() - suffix.size());
        }
    }
    auto it = halves.find(base);
    if (it == halves.end())
        throw std::invalid_argument("Unknown distribution: " + name);
    if (num_dests != 8)
        throw std::invalid_argument("Distribution " + name + " is defined for 8 belts only");
    std::vector<int> h = it->second;
    if (variant == "rev")
        return {h[3], h[2], h[1], h[0], h[0], h[1], h[2], h[3]};
    if (variant == "mid")
        return {h[0], h[1], h[2], h[3], h[0], h[1], h[2], h[3]};
    return {h[0], h[1], h[2], h[3], h[3], h[2], h[1], h[0]};
}


const int dir_stay = 0;
const int dir_up = 1;
const int dir_right = 2;
const int dir_down = 3;
const int dir_left = 4;


std::vector<char> TEG; 
std::vector<int> NEIGHBORS;

// We could use bool to save memory but it will take 20% more time to update
// We keep this as a global variable to save the need § pass it many times to find_path, get_TEG, and set_TEG

// Parameters, assigned by command line - should be used by the functions
int Lx;
int Ly;
int Lz;
int T;  // number of takts in the simulation not including warmup and cool down periods
int T1; // number of takts in the simulation including warmup and cool down periods
int cool_down;
bool verbose = false;
bool do_animation = false;
int costFactor = 100;
bool funnel = true;
int bufferSize = 0; // buffer size = 0 means unit cannot wait on funnel
int bufferExitRate = 1; // buffer exit rate from funnel to linear conveyor. 

int count_entered = 0; // should be global because used by find_path when do_animation == ture
int count_left = 0;
std::vector<std::list<std::tuple<int, std::tuple<int,int>, std::tuple<int,int>, int>>> AnimationData;
// will be populated only if do_animation == true.

argparse::ArgumentParser program("sorting");

// functions to access the 4-dim array that represents TEG
bool get_TEG(int node, int t, int d) {

    int teg = (int)TEG[((node * T1) + t) * 5 + d];
    if (teg > 0)
        return 1;
    else
        return 0;
}

void init_TEG(int node, int t, int d, int v) {

    TEG[((node * T1) + t) * 5 + d] = v;

}

void update_TEG(int node, int t, int d, int v) {

    TEG[((node * T1) + t) * 5 + d] = (char)((int)TEG[((node * T1) + t) * 5 + d] - v);

}

// functions to access the 3-dim array that represents NEIGHBORS
int get_NEIGHBORS(int node, int d) {

    return NEIGHBORS[node * 5 + d];
 
}

void set_NEIGHBORS(int node, int d, int v) {

    NEIGHBORS[node * 5 + d] = v;

}

int get_X_Node(int node) {

    return node % Lx;

}

int get_Y_Node(int node, int x) {

    return (node - x) / Lx;

}

// function to faciltate acess to the 2d and 3d arrays
int c3d(int node, int t) {
    return node * cool_down + t;
}

int set_node(int x, int y) {
    return x + Lx * y;
}
/*
int c3d(int x,int y,int t) {
    return (x + Lx * y) * cool_down + t;
}

int c2d(int x,int y) {
    return x + Lx * y;
}
*/

// Function to split a string by a substring
std::vector<std::string> splitString(const std::string& input, const std::string& delimiter) {
    std::vector<std::string> tokens;

    size_t start = 0, end = 0;
    while ((end = input.find(delimiter, start)) != std::string::npos) {
        tokens.push_back(input.substr(start, end - start));
        start = end + delimiter.length();
    }

    // Add the last token
    tokens.push_back(input.substr(start));

    return tokens;
}

double calculateMean(const std::vector<double_t>& data, std::string& blocks) {
    double sum = 0.0;
    for (double value : data) {
        sum += value;
        blocks = blocks + std::to_string(value) + ',';
    }
    return sum / data.size();
}

double calculateStandardDeviation(const std::vector<double_t>& data, double &mean, std::string &blocks) {
    // Calculate the mean
    mean = calculateMean(data, blocks);

    // Calculate the squared differences
    double squaredDifferencesSum = 0.0;
    for (double value : data) {
        double difference = value - mean;
        squaredDifferencesSum += difference * difference;
    }

    // Calculate the mean of squared differences
    double meanOfSquaredDifferences = squaredDifferencesSum / data.size();

    // Take the square root to get the standard deviation
    double standardDeviation = std::sqrt(meanOfSquaredDifferences);

    return standardDeviation;
}

// this function find the shortest path on the TEG and update the TEG acordignly
// the function returns the number of moves require to acomplishe the retrival
// the flow time value is returned in a by referance argument
int find_path(int t_base, int node_0, int dest, std::list<std::tuple<int, int>> OutputsWithDest, std::list<std::tuple<int, int>> Funnels, std::list<std::tuple<int, int>> Belts, int &flow_time, long int &_total_nodes) {
    
    std::vector<int> from_node((Lx * Ly + 2 * Lz) *cool_down); // value 0-4 - origin node from which we arrive at the node
    std::vector<int> from_direction((Lx * Ly + 2 * Lz) * cool_down); // value 0-4 - direction from which we arrive at the node
    std::vector<int32_t> cost((Lx * Ly + 2 * Lz) *cool_down, std::numeric_limits<int32_t>::max());
    std::vector<int16_t> scanned((Lx * Ly + 2 * Lz), -1);
    std::list<int> OutputsValid;
    std::vector<int> earliest_out(cool_down, std::numeric_limits<int32_t>::max());

    int x_0 = get_X_Node(node_0);
    int y_0 = get_Y_Node(node_0, x_0);

    cost[c3d(node_0,0)] = 0;
    int t = 0;
    std::list <int> open_nodes;
    std::list <int> new_nodes;
    //std::list<std::tuple<int,int>> open_nodes;
    //std::list<std::tuple<int,int>> new_nodes;
    int number_of_movements = 0;
    
    open_nodes.push_back(node_0);
    
    //find node_belt
    int node_belt = node_0;
    int node_funnel = node_0;
    for (const auto& belt : Belts) {
        node_belt = std::get<0>(belt);
        int z_temp = std::get<1>(belt);

        if (z_temp == dest)
            break;
    }

    //find node_funnel
    for (const auto& funnel : Funnels) {
        node_funnel = std::get<0>(funnel);
        int z_temp = std::get<1>(funnel);

        if (z_temp == dest)
            break;
    }

    //build list of valid outputs
    for (const auto& output : OutputsWithDest) {
        int node_out = std::get<0>(output);
        int z_temp = std::get<1>(output);

        if (z_temp == dest)
            OutputsValid.push_back(node_out);
    }

    //to know if need to move Up or Down
    //suitable only for case that all outs of same dest are on same Y
    int x_belt = get_X_Node(node_belt);
    int y_belt = get_Y_Node(node_belt, x_belt);
  
    // Forward iterations
    bool found_belt = false;
    bool found_out = false;
    bool found_funnel = false;

    while(not found_belt) {
        _total_nodes += (long)open_nodes.size();
        for (const auto& curr_node : open_nodes) {
            int x = get_X_Node(curr_node);
            int y = get_Y_Node(curr_node, x);

            //check if reached belt
            if (curr_node == node_belt) {
                found_belt = true;
                break; // destination was found
            }
           
            if (t+1 >= cool_down) {
                std::cout << "Panic: path is longer than the value of cool_down = "<< cool_down << " at takt " << t_base << " at count_entered " << count_entered << " at node " << curr_node << std::endl;
                exit(1);
            }

            /* const int dir_stay = 0;
            const int dir_up = 1;
            const int dir_right = 2;
            const int dir_down = 3;
            const int dir_left = 4;*/

            //default dirs = { dir_up,dir_right,dir_left,dir_stay,dir_down }
            //int dirs[5] = { dir_up,dir_right,dir_left,dir_stay,dir_down };
            int dirs[5] = { dir_up,dir_stay,dir_right,dir_left,dir_down };

            //replace up and down
            if (y_belt < y)
            {
                dirs[0] = dir_down;
                dirs[4] = dir_up;
            }

            if (y_belt >= y and x_0 > 0)
            {
                //case 1 - seacrh in the order of up,stay,right,left,down
                //dirs[5] = { dir_up,dir_stay,dir_right,dir_left,dir_down };
            }
            else if (y_belt >= y and x_0 == 0 and y_0 > 0)
            {
                //case 2 - seacrh in the order of right,stay,up,down,left
                dirs[0] = dir_right;
                dirs[1] = dir_stay;
                dirs[2] = dir_up;
                dirs[3] = dir_down;
                dirs[4] = dir_left;
            }
            else if (y_belt < y and x_0 > 0)
            {
                //case 3 - seacrh in the order of down,stay,right,left,up
                dirs[0] = dir_down;
                dirs[1] = dir_stay;
                dirs[2] = dir_right;
                dirs[3] = dir_left;
                dirs[4] = dir_up;
            }
            else if (y_belt < y and x_0 == 0 and y_0 < y_belt)
            {
                //case 4 - seacrh in the order of right,stay,down,up,left
                dirs[0] = dir_right;
                dirs[1] = dir_stay;
                dirs[2] = dir_down;
                dirs[3] = dir_up;
                dirs[4] = dir_left;
            }

            //loop on dirs by dirs order
            for (int dd=0; dd < 5; dd++)
            {
                int d = dirs[dd];

                if (get_TEG(curr_node, t_base + t, d))
                {
                    int next_node = get_NEIGHBORS(curr_node, d);
                    if (next_node > -1)
                    {
                        //13-11-24 add costFactor (instead of 1) for each time-step
                        if (cost[c3d(next_node, t + 1)] > cost[c3d(curr_node, t)] + costFactor + (d > 0))
                        {
                            if (next_node == node_funnel and d>0)
                            {
                                //scan from_node back from curr_node to define the earliest time entered to output
                                bool entryTime_found = false;
                                int t_temp = t;
                                while (not entryTime_found)
                                {
                                    int temp_node = from_node[c3d(curr_node, t_temp)];
                                    if (temp_node != curr_node)
                                    {
                                        entryTime_found = true;
                                        //if lower than previous earliest_out for this specific funnel time then update it
                                        //and select the path with that output
                                        if (earliest_out[t] > t_temp)
                                        {
                                            earliest_out[t] = t_temp;

                                            cost[c3d(next_node, t + 1)] = cost[c3d(curr_node, t)] + costFactor + (d > 0);
                                            from_node[c3d(next_node, t + 1)] = curr_node;
                                            from_direction[c3d(next_node, t + 1)] = d;

                                            //make sure didnt scan on current iteration
                                            if (scanned[next_node] < t) {
                                                new_nodes.push_back(next_node);
                                                scanned[next_node] = t;
                                            }
                                        }
                                    }
                                    else
                                        t_temp--;
                                }
                            }
                            else
                            {
                                cost[c3d(next_node, t + 1)] = cost[c3d(curr_node, t)] + costFactor + (d > 0);
                                from_node[c3d(next_node, t + 1)] = curr_node;
                                from_direction[c3d(next_node, t + 1)] = d;

                                //make sure didnt scan on current iteration
                                if (scanned[next_node] < t) {
                                    new_nodes.push_back(next_node);
                                    scanned[next_node] = t;
                                }
                            }
                        }
                    }
                }
            }
        }
        t++;
        open_nodes = new_nodes;
        new_nodes.clear();
    }
   
    //remove 1 from t becuase of t++ from 3 rows up
    t--;

    // cost = costFactor per step + 1 per non-wait transition; t is the layer of the belt node
    number_of_movements = cost[c3d(node_belt, t)] - costFactor * t;

    std::list<std::tuple<int, int, int>> path;  // (x,y, dir)

    // Backward iteration and update TEG
    node_funnel = from_node[c3d(node_belt, t)];
    int cur_move_dir = from_direction[c3d(node_belt, t)];
    //for funnel -> belt decrease only current move. dont decrease the Stay move to allow buffer moves
    update_TEG(node_funnel, t_base + t - 1, cur_move_dir, 1);

    //get funnel node
    int node = node_funnel;
    t--; //decrease 1 from t before loop (funnel->belt move was before loop)
    
    bool last_node = true;

    //26-12-24 get average x_belt, y_belt by outs (for animation)
    if (do_animation)
    {
        //specific for belts on north side
        int avg_count = 0;
        int avg_x_belt = 0;
        int avg_y_belt = 0;
        for (const auto& output : OutputsWithDest) {
            int node_out = std::get<0>(output);
            int z_out = std::get<1>(output);

            //find average over all outputs with this dest
            if (z_out == dest)
            {
                int x_out = get_X_Node(node_out);
                int y_out = get_Y_Node(node_out, x_out);

                avg_count++;
                avg_x_belt = avg_x_belt + x_out;
                avg_y_belt = avg_y_belt + y_out;
            }
        }

        x_belt = std::ceil(avg_x_belt / avg_count);

        y_belt = std::ceil(avg_y_belt / avg_count) + 2;
        //till here
    }

    while (t>0) {
        int orig_node = from_node[c3d(node, t)];
        cur_move_dir = from_direction[c3d(node, t)];
 
        if (orig_node == node_funnel)
        {
            //if orig_node is also funnel then remove buffer capacity
            update_TEG(orig_node, t_base + t - 1, dir_stay, 1);
        }
        else
        {
            //delete all arcs that leave the origin
            //including the stay move where orig_node = node
            for (int d = 0; d < 5; d++)
                update_TEG(orig_node, t_base + t - 1, d, 1);
        }

        //in case of funnel decraese 1 from all outputs connected to that funnel      
        /* not needed 
        if (node == funnel_node)
        {
            //21-12-24 only if stay arc capacity + move arc capacity of the funnel is 0 for time t (not t-1)?!
            int stayVal = get_TEG(node, t_base + t, dir_stay);
            int moveVal = get_TEG(node, t_base + t, cur_move_dir);
            if (stayVal <= 0 and moveVal <= 0)
            {
                for (const auto& output : OutputsWithDest) {
                    int node_out = std::get<0>(output);
                    int z_out = std::get<1>(output);

                    //find all outputs with this dest expect orig_node
                    if (z_out == dest && node_out != orig_node)
                        update_TEG(node_out, t_base + t - 1, cur_move_dir, 1);
                }
            }
        }
        */

        if (node != node_belt && node != node_funnel)
        {
            //delete all arcs that enter the destination
            //get all neighbors of current node
            int node_r = get_NEIGHBORS(node, dir_right);
            int node_l = get_NEIGHBORS(node, dir_left);
            int node_u = get_NEIGHBORS(node, dir_up);
            int node_d = get_NEIGHBORS(node, dir_down);

            //prevent double updates
            if (node_r > -1 and node_r != orig_node)
                update_TEG(node_r, t_base + t - 1, dir_left, 1); //from right neighbor the move is to left
            if (node_l > -1 and node_l != orig_node)
                update_TEG(node_l, t_base + t - 1, dir_right, 1); //from left neighbor the move is to right
            if (node_u > -1 and node_u != orig_node)
                update_TEG(node_u, t_base + t - 1, dir_down, 1); //from up neighbor the move is to down
            if (node_d > -1 and node_d != orig_node)
                update_TEG(node_d, t_base + t - 1, dir_up, 1); //from down neighbor the move is to up

            //no need - addressed on above for loop
            //update_TEG(node, t_base + t - 1, dir_stay, 1);

            if (cur_move_dir != dir_stay)
            {
                // Delete all arcs that enter the origin from a direction != current movement direction
                //get all neighbors of origin node
                int orig_node_r = get_NEIGHBORS(orig_node, dir_right);
                int orig_node_l = get_NEIGHBORS(orig_node, dir_left);
                int orig_node_u = get_NEIGHBORS(orig_node, dir_up);
                int orig_node_d = get_NEIGHBORS(orig_node, dir_down);

                if (orig_node_r > -1 and cur_move_dir != dir_left)
                    update_TEG(orig_node_r, t_base + t - 1, dir_left, 1); //from right neighbor the move is to left
                if (orig_node_l > -1 and cur_move_dir != dir_right)
                    update_TEG(orig_node_l, t_base + t - 1, dir_right, 1); //from left neighbor the move is to right
                if (orig_node_u > -1 and cur_move_dir != dir_down)
                    update_TEG(orig_node_u, t_base + t - 1, dir_down, 1); //from up neighbor the move is to down
                if (orig_node_d > -1 and cur_move_dir != dir_up)
                    update_TEG(orig_node_d, t_base + t - 1, dir_up, 1); //from down neighbor the move is to up

                // Delete all arcs that leaves the destination at time t-1 at a direction != current movement direction
                if (cur_move_dir != dir_right) update_TEG(node, t_base + t - 1, dir_right, 1);
                if (cur_move_dir != dir_left) update_TEG(node, t_base + t - 1, dir_left, 1);
                if (cur_move_dir != dir_up) update_TEG(node, t_base + t - 1, dir_up, 1);
                if (cur_move_dir != dir_down) update_TEG(node, t_base + t - 1, dir_down, 1);
            }
        }
        
        // As everything is stored in the animation file we actual do not need to construct path - we leave it here for now only for QA purposes
        int x_node = get_X_Node(node);
        int y_node = get_Y_Node(node, x_node);
        int x_orig_node = get_X_Node(orig_node);
        int y_orig_node = get_Y_Node(orig_node, x_orig_node);

        path.push_front(std::make_tuple(x_node, y_node, cur_move_dir));
        
        if (do_animation)
        {
            int t_animation = t_base + t - 1;

            //specific for belts on north side
            if (node == node_funnel)
            {
                x_node = x_belt;
                y_node = y_belt - 1;
            }
            if (orig_node == node_funnel)
            {
                x_orig_node = x_belt;
                y_orig_node = y_belt - 1;
            }
            //til here

            if (last_node) //set destination as belt
            {      
                AnimationData[t_animation].emplace_back(std::make_tuple(count_entered, std::make_tuple(x_orig_node, y_orig_node), std::make_tuple(x_belt, y_belt), false));
                //add additional steps for aisle moves (random numer of moves up + 1 move to right or left)
                y_orig_node = y_belt;
                int y_dest_node = y_belt + 1;

                int aisle_length = 5;
                std::random_device rd;
                std::mt19937 aisle_rng(rd()); // Mersenne Twister generator, seeded with our determinstic seed to allow consistencey
                std::uniform_int_distribution<> rand_aisle(0, aisle_length);
                int moves = rand_aisle(aisle_rng);
                for (int m = 1; m <= moves; m++)
                {
                    //add up moves only
                    AnimationData[t_animation+m].emplace_back(std::make_tuple(count_entered, std::make_tuple(x_belt, y_orig_node), std::make_tuple(x_belt, y_dest_node), false));
                    y_orig_node = y_dest_node;
                    y_dest_node++;
                }
                //add horizontal move (randomly select right/left)
                std::mt19937 gen(rd());
                std::uniform_int_distribution<int> dist(-1, 1);
                int direction = dist(gen) > 0 ? 1 : -1;

                AnimationData[t_animation + moves+1].emplace_back(std::make_tuple(count_entered, std::make_tuple(x_belt, y_dest_node), std::make_tuple(x_belt+ direction, y_dest_node), true));
            }
            else
                AnimationData[t_animation].emplace_back(std::make_tuple(count_entered, std::make_tuple(x_orig_node, y_orig_node), std::make_tuple(x_node, y_node), false));
        }

        t--;
        last_node = false;
        node = orig_node;
    }
    
    path.push_front(std::make_tuple(x_0, y_0, -1));
    
    if (verbose) {
        std::cout << "(" << x_0 << "," << y_0 << ") => (" << x_belt << "," << y_belt << ") : ";
        for (const auto& step : path)
            std::cout << "(" << std::get<0>(step) <<"," << std::get<1>(step) <<" -- " << std::get<2>(step) << ") -> ";
        
        std::cout << std::endl;
        
    }
        
    flow_time = int(path.size()-1);

    return number_of_movements;
}


int main(int argc, const char * argv[]) {
    
    program.add_argument("-V","--verbose")
      .help("increase output verbosity")
      .default_value(false)
      .implicit_value(true);
    
    program.add_argument("-a","--animation")
      .help("Export an animation file")  //named script_{Lx}x{Ly}_T{T}_s{seed}.txt
      .default_value(false)
      .implicit_value(true);
    
    program.add_argument("-x", "--Lx")
        .help("Horizontal deiminsion of the Grid")
        .default_value(10) // default value if argument is not provided
        .scan<'i', int>(); // 'i' indicates an integer type

    program.add_argument("-y", "--Ly")
        .help("Verical deiminsion of the Grid")
        .default_value(10) // default value if argument is not provided
        .scan<'i', int>(); // 'i' indicates an integer type
    
    program.add_argument("-T","--sim_time")
           .help("Active simulation time not including warmup and cool down. Assumed to be an integer multipliction of --block length")
           .default_value(5000) // default value if argument is not provided
           .scan<'i', int>(); // 'i' indicates an integer type
    
    program.add_argument("-c","--cool_down")
           .help("Number of takts in cool down period. If not define will use 2*(Lx+Ly)")
           .default_value(0) // default will be calculated as 2*(Lx+Ly)
           .scan<'i', int>(); // 'i' indicates an integer type

    program.add_argument("-s","--seed")
           .help("Random seed (must be non negative)")
           .default_value(0) // default will be calculated as 2*(Lx+Ly)
           .scan<'i', int>(); // 'i' indicates an integer type
    
    program.add_argument("-w","--warmup")
           .help("Number of warmup takts (if zero - use 2*(Lx+Ly)")
           .default_value(0) // default will be calculated as (Lx+Ly)
           .scan<'i', int>(); // 'i' indicates an integer type
    
    program.add_argument("-r", "--results")
           .help("Specify the results file")
           .default_value(std::string("results.csv"));

    program.add_argument("-d", "--design")
        .help("Specify the desgin file")
        .default_value(std::string("Grid_Layout_5x8_F2_Z3.txt"));

    program.add_argument("-H","--header")
      .help("Print header line to the out csv file")
      .default_value(false)
      .implicit_value(true);
  
    program.add_argument("-bl", "--block")
        .help("Block Length for statistical inference")
        .default_value(100)
        .scan<'i', int>(); // 'i' indicates an integer type

    program.add_argument("-f", "--funnel")
        .help("Grid with funnels")
        .default_value(false)
        .implicit_value(true);

    program.add_argument("-b", "--buffer")
        .help("Funnel buffer size")
        .default_value(0) // default=0 means limited to 1 unit!
        .scan<'i', int>(); // 'i' indicates an integer type

    program.add_argument("-e", "--exit_rate")
        .help("Exit rate from buffer")
        .default_value(1) // default=1 means 1 unit per time step
        .scan<'i', int>(); // 'i' indicates an integer type

    program.add_argument("-dis", "--distribution")
        .help("Destination profile: uniform, discreteG, discreteGrev or discreteGmid (G = 5,10,15,20,25)")
        .default_value(std::string("uniform"));

    program.add_argument("--weights")
        .help("Comma-separated integer weights per destination (overrides --distribution)")
        .default_value(std::string(""));

    program.add_argument("--audit")
        .help("Check counted departures against the discharge capacity used in the TEG")
        .default_value(false)
        .implicit_value(true);

    program.add_argument("--step_timing")
        .help("Time the first N steps after warmup individually, print TIMING lines and stop")
        .default_value(0)
        .scan<'i', int>();

    try {
      program.parse_args(argc, argv);
    }
    catch (const std::exception& err) {
      std::cerr << err.what() << std::endl;
      std::cerr << program;
      std::exit(1);
    }

    if (program["--verbose"] == true) {
      std::cout << "Verbosity enabled" << std::endl;
        verbose = true;
    }
    
    Lx = program.get<int>("--Lx");
    Ly = program.get<int>("--Ly");
    Lz = 0;
    T = program.get<int>("--sim_time");
    cool_down = program.get<int>("--cool_down");
    int seed = program.get<int>("--seed");
    int warmup = program.get<int>("--warmup");

    int blockLength = program.get<int>("--block");
    int blockNum = T / blockLength;

    if (program["--funnel"] == true)
    {
        funnel = true;
        bufferSize = program.get<int>("--buffer");
        bufferExitRate = program.get<int>("--exit_rate");
    }

    std::list<int> itemDest;
           
    std::ofstream outFile(program.get<std::string>("--results"), std::ios::app);
    //std::ofstream outFileWip(program.get<std::string>("--wipResults"), std::ios::app);
    
    if (outFile.is_open()) {
        if (program["--header"] == true)
            outFile << "file name,Lx x Ly,cells,T,seed,warmup,funnel,buffer size,buffer exit rate,cool down,number entered,number left,# movements,total flow time,entrance rate,exit rate,mean movements,mean flow time,std flow time,# of blocks,std block exit rate,simulation time,time ratio,total nodes,distribution type,audit,version,out blocks" << std::endl;
    } else {
        std::cerr << "Error: Unable to open file '" << program.get<std::string>("--results") << "' for appending";
        exit(1);
    }
    outFile.close();

    //read data from input file
    std::string fileName = program.get<std::string>("--design");
    std::ifstream inputFile(program.get<std::string>("--design"));

    if (fileName == "")
    {
        std::cerr << "Error: Missing File Name";
        exit(1);

    }

    // Check if the file is open
    if (!inputFile.is_open()) {
        std::cerr << "Error opening the file!" << std::endl;
        return 1; // Return an error code
    }

    // Read and display the content line by line
    std::list<int> Inputs;
    std::list<int> Outputs;
    std::list<std::tuple<int, int>> OutputsWithDest;
    std::list<int> Dests;
    std::list<int> Inactive;
    std::list<std::tuple<int, int>> Funnels;
    std::list<std::tuple<int, int>> Belts;

    int lineNum = 1;

    std::string line;
    while (std::getline(inputFile, line) and lineNum < 5) {
        if (lineNum == 1)
        {
            //x,y
            std::string delimiter = ",";

            std::vector<std::string> tokens = splitString(line, delimiter);

            // Display the tokens
            Lx= std::stoi(tokens.at(0));
            Ly = std::stoi(tokens.at(1));
        }
        else if (lineNum == 2)
        {
            //inputs
            std::string delimiter = "),(";
            std::vector<std::string> tokens = splitString(line, delimiter);
            for (const auto& token : tokens) {
                std::string tmp = token;
                //remove '(' if first and ')' if last
                if (tmp[0] == '(') tmp = tmp.substr(1);
                if (tmp[tmp.length() - 1] == ')') tmp = tmp.substr(0, tmp.length() - 1);
                std::vector<std::string> tokens2 = splitString(tmp, ",");
                int node = set_node(std::stoi(tokens2.at(0)), std::stoi(tokens2.at(1)));
                Inputs.push_back(node);
            }
        }
        else if (lineNum == 3)
        {
            //outputs
            std::string delimiter = "),(";

            std::vector<std::string> tokens = splitString(line, delimiter);
            for (const auto& token : tokens) {
                std::string tmp = token;
                if (tmp[0] == '(') tmp = tmp.substr(1);
                if (tmp[tmp.length() - 1] == ')') tmp = tmp.substr(0, tmp.length() - 1);
                std::vector<std::string> tokens2 = splitString(tmp, ",");
                int node = set_node(std::stoi(tokens2.at(0)), std::stoi(tokens2.at(1)));
                Outputs.push_back(node);
                OutputsWithDest.push_back(std::make_tuple(node, std::stoi(tokens2.at(2))));
                
                //list of distinct destinations
                auto it = std::find(Dests.begin(), Dests.end(), std::stoi(tokens2.at(2)));
                if (it == Dests.end())
                {
                    Dests.push_back(std::stoi(tokens2.at(2)));

                    //TODO: need to find funnel min-max * for animation only
                                        
                    int funnel_node = Lx * Ly + Lz * 2;

                    //add FUNNEL - array of funnels (1 step away from x_out,y_out)
                    Funnels.push_back(std::make_tuple(funnel_node, std::stoi(tokens2.at(2))));

                    //add Belts - array of Belts (2 steps away from x_out,y_out)
                    int belt_node = Lx * Ly + Lz * 2 + 1;
                    Belts.push_back(std::make_tuple(belt_node, std::stoi(tokens2.at(2))));

                    Lz++;
                }
            }
        }
        else if (lineNum == 4 and line.length() > 2)
        {
            //inactive cells
            std::string delimiter = "),(";

            std::vector<std::string> tokens = splitString(line, delimiter);
            for (const auto& token : tokens) {
                std::string tmp = token;
                if (tmp[0] == '(') tmp = tmp.substr(1);
                if (tmp[tmp.length() - 1] == ')') tmp = tmp.substr(0, tmp.length() - 1);
                std::vector<std::string> tokens2 = splitString(tmp, ",");
                int node = set_node(std::stoi(tokens2.at(0)), std::stoi(tokens2.at(1)));
                Inactive.push_back(node);
            }
        }
        lineNum++;
        std::cout << line << std::endl;
    }

    // Close the file
    inputFile.close();

    std::mt19937 rng(seed); // Mersenne Twister generator, seeded with our deterministic seed

    // Destination weights (index = destination id in the layout file)
    std::string dest_distribution = program.get<std::string>("--distribution");
    std::vector<int> dest_weights;
    try {
        std::string weights_arg = program.get<std::string>("--weights");
        if (weights_arg != "") {
            std::stringstream ss(weights_arg);
            std::string item;
            while (std::getline(ss, item, ','))
                dest_weights.push_back(std::stoi(item));
            dest_distribution = "weights:" + weights_arg;
            std::replace(dest_distribution.begin(), dest_distribution.end(), ',', ';');
        }
        else
            dest_weights = profile_weights(dest_distribution, int(Dests.size()));
    }
    catch (const std::exception& err) {
        std::cerr << "Error: " << err.what() << std::endl;
        exit(1);
    }
    if (int(dest_weights.size()) != int(Dests.size())) {
        std::cerr << "Error: " << dest_weights.size() << " weights for " << Dests.size() << " destinations" << std::endl;
        exit(1);
    }
    int total_weight = 0;
    for (int w : dest_weights) {
        if (w < 0) { std::cerr << "Error: negative weight" << std::endl; exit(1); }
        total_weight += w;
    }
    if (total_weight <= 0) { std::cerr << "Error: weights sum to zero" << std::endl; exit(1); }


    if (cool_down == 0)  cool_down = 6 * (Lx + Ly);
    if (warmup == 0) warmup = 6 * (Lx + Ly);
    T1 = T + cool_down + warmup;

    if (program["--animation"] == true) {
        do_animation = true;
        AnimationData.resize(T1);
    }

    std::cout << "Initializing TEG...\n";

    //08-10-24 build array of cells to define per each cell upto 5 movement options: Stay,Up,Right,Down,Left,
    /* const int dir_stay = 0;
    const int dir_up = 1;
    const int dir_right = 2;
    const int dir_down = 3;
    const int dir_left = 4;*/
    //if option is valid then set cell number, otherwise set -1

    NEIGHBORS.resize((Lx* Ly + 2 * Lz) * 5);

    //build Neighbors
    for (int x = 0; x < Lx; x++) for (int y = 0; y < Ly; y++) for (int d = 0; d < 5; d++)
    {
        int node = set_node(x, y);

        int x_n = x;
        int y_n = y;
        if (d == 1)
            y_n = y + 1;
        else if (d == 2)
            x_n = x + 1;
        else if (d == 3)
            y_n = y -1;
        else if (d == 4)
            x_n = x - 1;

        bool valid = true;
        int node_n = set_node(x_n, y_n);
        int node_belt = -1;

        //check if node is output
        auto out = std::find(Outputs.begin(), Outputs.end(), node);
        if (out != Outputs.end()) //output found
        {
            //find matching direction by x/y of output
            //problem - how to define direction if output on corner... (2 directions result as valid)
            //currently selecting the up/down option
            if (d == 0)
                valid = true;
            else if (y == Ly - 1 and d == dir_up)
                valid = true;
            else if (y == 0 and d == dir_down)
                valid = true;
            else if (x == Lx - 1 and d == dir_right and y != Ly - 1 and y != 0)
                valid = true;
            else if (x == 0 and d == dir_left and y != Ly - 1 and y != 0)
                valid = true;
            else
                valid = false;
        }
        else if (x_n < 0 or y_n < 0 or x_n >= Lx or y_n >= Ly) //out of grid
            valid = false;

        if (valid)
        {
            //check to see if the neighbor is valid
            if (d > 0)
            {
                //2 cases: 1)for outputs, 2)for grid+inputs
                if (out != Outputs.end()) //output found
                {
                    //find funnel node

                    //first find dest of this output
                    int dest = 0;
                    for (const auto& output : OutputsWithDest) {
                        int node_out = std::get<0>(output);
                        int z_out = std::get<1>(output);

                        //find dest for this output
                        if (node == node_out)
                        {
                            dest = z_out;
                            break;
                        }
                    }

                    //find this dest on Funnels
                    for (const auto& funnel : Funnels) {
                        int node_funnel = std::get<0>(funnel);
                        int z_funnel = std::get<1>(funnel);

                        //find funnel for this dest
                        if (z_funnel == dest)
                        {
                            node_n = node_funnel;
                            break;
                        }
                    }
                    
                    //find node_belt
                    //find this dest on Belts
                    for (const auto& belt : Belts) {
                        node_belt = std::get<0>(belt);
                        int z_belt = std::get<1>(belt);

                        //find funnel for this dest
                        if (z_belt == dest)
                        {
                            break;
                        }
                    }
                }
                else
                {
                    int node_neighbor = set_node(x_n, y_n);
                    auto inact = std::find(Inactive.begin(), Inactive.end(), node_neighbor);
                    auto in = std::find(Inputs.begin(), Inputs.end(), node_neighbor);
                    if (inact != Inactive.end() || in != Inputs.end()) //input/inactive found
                        valid = false;
                }
            }
        }

        if (valid)
        {
            set_NEIGHBORS(node, d, node_n);
            
            //on outs add relation from funnel to belt and back from belt to funnel (for back iterations)
            if (out != Outputs.end() and d > 0)
            {
                //*** funnel node cannot define actual neighbors (excpet belt)
                //init node_n (funnel) to -1 for all directions
                set_NEIGHBORS(node_n, dir_down, -1);
                set_NEIGHBORS(node_n, dir_up, -1);
                set_NEIGHBORS(node_n, dir_left, -1);
                set_NEIGHBORS(node_n, dir_right, -1);

                //connect funnel to itself
                set_NEIGHBORS(node_n, dir_stay, node_n);

                //connect funnel and belt
                set_NEIGHBORS(node_n, d, node_belt);

                //set node_n (funnel) to the actual direction
                //NOTICE: this is only to define direction and not the actual node since can have multiple nodes 
                //since it is a loop then last of the output nodes is set as reperesenting neighbor
                if (d == dir_up)
                    set_NEIGHBORS(node_n, dir_down, node);
                else if (d == dir_down)
                    set_NEIGHBORS(node_n, dir_up, node);
                else if (d == dir_right)
                    set_NEIGHBORS(node_n, dir_left, node);
                else if (d == dir_left)
                    set_NEIGHBORS(node_n, dir_right, node);
               
                //init node_belt to -1 for all directions
                set_NEIGHBORS(node_belt, dir_down, -1);
                set_NEIGHBORS(node_belt, dir_up, -1);
                set_NEIGHBORS(node_belt, dir_left, -1);
                set_NEIGHBORS(node_belt, dir_right, -1);

                //set node_belt to the actual direction
                if (d == dir_up)
                    set_NEIGHBORS(node_belt, dir_down, node_n);
                else if (d == dir_down)
                    set_NEIGHBORS(node_belt, dir_up, node_n);
                else if (d == dir_right)
                    set_NEIGHBORS(node_belt, dir_left, node_n);
                else if (d == dir_left)
                    set_NEIGHBORS(node_belt, dir_right, node_n);
            }
        }
        else
            set_NEIGHBORS(node, d, -1);
    }

    auto start = std::chrono::high_resolution_clock::now();
    TEG.resize((Lx * Ly + 2 * Lz)* T1 * 5);
    
    //build TEG
    for(int x = 0; x <Lx; x++) for(int y=0; y <Ly; y++)
    {
        int node = set_node(x, y);
        //check if node is Output/ Inactive
        auto out = std::find(Outputs.begin(), Outputs.end(), node);
        auto inact = std::find(Inactive.begin(), Inactive.end(), node);

        for (int d = 0; d < 5; d++) 
        {
            for (int t = 0; t < T1; t++)
            {
                //block all arcs if current node is inactive
                if (inact != Inactive.end())
                {
                    init_TEG(node, t, d, 0);
                }
                if (out != Outputs.end()) //at Output - add arcs for stay and move to funnel 
                {
                    //add stay arcs for output
                    if (d == 0)
                        init_TEG(node, t, d, 1);
                    else
                        init_TEG(node, t, d, 0); //init all other arcs to 0. will be update later by actual direction

                    //find funnel from NEIGHBORS
                    if (d > 0)
                    {
                        int node_f = get_NEIGHBORS(node, d);
                        if (node_f > -1)
                        {
                            //21-12-24 set nodes capacity by actual values
                            init_TEG(node, t, d, 1); //set output -> funnel capacity = 1
                            init_TEG(node_f, t, d, bufferExitRate); //set funnel -> belt capacity = bufferExitRate
                            init_TEG(node_f, t, dir_stay, bufferSize); //set funnel stay capacity = bufferSize

                            /*
                            init_TEG(node, t, d, bufferSize + bufferExitRate); //1); //funnel node found -> set capacity of that direction to bufferSize+1

                            init_TEG(node_f, t, d, bufferExitRate); //set capacity of move from funnel node ->belt 

                            //stay capacity in funnel is limited by gap between buffer size and buffer exit rate
                            //??? an arc from funnel to belt also decreases the value of the stay
                            //therefore the limit should be only by the buffer size?!
                            init_TEG(node_f, t, dir_stay, bufferSize);

                            //if (bufferSize+1 > bufferExitRate)
                            //    init_TEG(node_f, t, dir_stay, bufferSize+1 - bufferExitRate);
                            //else
                            //    init_TEG(node_f, t, dir_stay, 0);
                            */
                        }
                    }
                }
                else
                {
                    //add arcs for stay
                    if (d == 0)
                        init_TEG(node, t, d, 1);
                    else
                    {
                        int node_n = get_NEIGHBORS(node, d);
                        //add arcs for move if next_node > -1
                        if (node_n > -1)
                            init_TEG(node, t, d, 1);
                        else
                            init_TEG(node, t, d, 0);
                    }
                }
            }
        }
    }

    auto end = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    std::cout << "Time taken to initialize TEG: " << duration.count() << " milliseconds" << std::endl;
    std::cout << "Simulating rectangular " << Lx << "x" << Ly << " system with " << Inputs.size() << " inputs and " << Outputs.size() << " outputs" << "  T=" << T << "  warmup=" << warmup << "  cool_down=" << cool_down <<std::endl;
    
    start = std::chrono::high_resolution_clock::now();
    int total_number_of_movements = 0;
    int total_flow_time = 0;
    double total_flow_time_square = 0;
    
    int flow_time = 0;
    int count_before_warmup = 0;
    int count_left_no_warm_no_cool = 0;
    long int total_nodes = 0; // total number of scanned nodes
    std::vector<double_t> items_enter(blockNum, 0);
    std::vector<double_t> items_leave(blockNum, 0);
    
    // Audit and per-step timing (optional)
    const bool do_audit = (program["--audit"] == true);
    const int step_timing = program.get<int>("--step_timing");
    std::vector<int> scheduled_by_dest(Lz, 0);   // departures counted in the window, per destination
    std::vector<long long> step_ns(step_timing > 0 ? step_timing : 0, 0);
    std::vector<int> step_admissions(step_timing > 0 ? step_timing : 0, 0);

    // Simulating dynamic sorting
    for (int t = 0; t < T+warmup; t++) {
        if (step_timing > 0 && t == warmup + step_timing) break;
        const int entered_at_step_start = count_entered;
        auto step_start = std::chrono::steady_clock::now();
        if (t % ((T + warmup)/10) == 0 and t > 0) std::cout << 100 * t / (T + warmup) << "% done." << std::endl;
        if (verbose)  std::cout << "************ Takt:" << t << " ************** " << std::endl;
        if (t==warmup) {
            count_before_warmup = count_entered;
            total_number_of_movements = 0;
            total_flow_time = 0;
            total_flow_time_square = 0;
        }
        //loop on Inputs
        for (const auto& input : Inputs) {
            int node_0 = input;
            if (get_TEG(node_0,t, dir_stay)) {
                int dest = draw_destination(rng, dest_weights, total_weight);

                if (do_animation) itemDest.emplace_back(dest);
                int num_of_movements = find_path(t, node_0 , dest, OutputsWithDest, Funnels, Belts, flow_time, total_nodes);
                total_number_of_movements += num_of_movements;
                total_flow_time += flow_time;

                if (t >= warmup)
                {
                    items_enter[(t - warmup) / blockLength] += 1; //save items entered per block
                }
                // the item is discharged from its funnel to the belt at step t + flow_time (reserved slot)
                const int discharge_step = t + flow_time;
                if (discharge_step >= warmup && discharge_step < warmup + T)
                {
                    count_left_no_warm_no_cool++;
                    items_leave[(discharge_step - warmup) / blockLength] += 1; //save items left per block
                    scheduled_by_dest.at(dest)++;
                }
                total_flow_time_square += std::pow(flow_time, 2);
                count_entered++;
                count_left++;
            }
        }
        if (step_timing > 0 && t >= warmup) {
            auto step_end = std::chrono::steady_clock::now();
            step_ns[t - warmup] = std::chrono::duration_cast<std::chrono::nanoseconds>(step_end - step_start).count();
            step_admissions[t - warmup] = count_entered - entered_at_step_start;
        }
    }
    
    end = std::chrono::high_resolution_clock::now();
    duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    int entered_after_warmup = count_entered- count_before_warmup;
    std::cout << "Simulation time: " << duration.count() << " milliseconds" << std::endl;
    std::cout << "Total number of items entered: " << count_entered << " in " << T+warmup << " takts. The rate is " << float(count_entered) / float(T + warmup) << std::endl;
   
    std::cout << "Total number of items entered after warmup: " << entered_after_warmup << " in " << T << " takts. The rate (after warmup) is " << float(entered_after_warmup) / float(T) << std::endl;

    std::cout << "Total number of items left: " << count_left << " in " << T + warmup << " takts. The rate is " << float(count_left) / float(T + warmup) << std::endl;

    std::cout << "Total number of items left after warmup beofre cool down: " << count_left_no_warm_no_cool << " in " << T << " takts. The rate (after warmup) is " << float(count_left_no_warm_no_cool) / float(T) << std::endl;

    std::cout << "Sim time / realtime ratio (takt = second): " << float(duration.count()) / (float((T + warmup)*1000)) << " in " << T + warmup << " takts (less than 1 is good)" << std::endl;
    
    std::cout << "Total number of movements (of items that entered aftetr warmup): " << total_number_of_movements << std::endl;
    std::cout << "Total flow time (of items enter aftetr warmup): " << total_flow_time << std::endl;
    std::cout << "Mean flow time: " << float(total_flow_time) / entered_after_warmup << std::endl;
    std::cout << "Total number of nodes: " << total_nodes << std::endl;
    
    double mean = 0;
    std::string blocks = "";
    int L = count_entered - count_before_warmup;
    double stdBlockLeft = calculateStandardDeviation(items_leave, mean, blocks);
    double stdFlowTime = std::sqrt(std::max(0.0, total_flow_time_square / L - std::pow(double(total_flow_time) / L, 2)));

    if (step_timing > 0) {
        for (int i = 0; i < step_timing; i++)
            std::cout << "TIMING," << i << "," << step_admissions[i] << "," << step_ns[i] << std::endl;
        return 0;
    }

    // Audit: departures counted from path timestamps must equal the discharge capacity used in the TEG
    std::string audit = "off";
    if (do_audit) {
        audit = "ok";
        for (const auto& f : Funnels) {
            const int node_f = std::get<0>(f);
            const int z = std::get<1>(f);
            int belt_dir = -1;
            for (const auto& o : OutputsWithDest)
                if (std::get<1>(o) == z)
                    for (int d = 1; d < 5; d++)
                        if (get_NEIGHBORS(std::get<0>(o), d) == node_f) belt_dir = d;
            if (belt_dir < 0) { audit = "no-funnel-direction"; break; }
            int used = 0;
            for (int t = warmup; t < warmup + T; t++) {
                const int residual = (int)TEG[((node_f * T1) + t) * 5 + belt_dir];
                if (residual < 0 || residual > bufferExitRate) { audit = "FAIL-residual"; break; }
                used += bufferExitRate - residual;
            }
            std::cout << "AUDIT," << z << "," << scheduled_by_dest.at(z) << "," << used << std::endl;
            if (audit == "ok" && used != scheduled_by_dest.at(z)) audit = "FAIL";
        }
    }

    outFile.open(program.get<std::string>("--results"), std::ios::app);
    outFile << fileName << "," << Lx <<"x" << Ly << "," << Lx*Ly << "," << T << "," << seed << "," << warmup << "," << funnel << "," << bufferSize << "," << bufferExitRate << "," << cool_down << "," << L << "," << count_left_no_warm_no_cool << "," << total_number_of_movements << "," << total_flow_time << "," << float(entered_after_warmup) / float(T) << "," << float(count_left_no_warm_no_cool) / float(T) << "," << float(total_number_of_movements) / entered_after_warmup << "," << float(total_flow_time) / entered_after_warmup << "," << stdFlowTime << "," << items_leave.size() << "," << stdBlockLeft << "," << duration.count() << "," << float(duration.count()) / (T * 1000) << "," << total_nodes << "," << dest_distribution << "," << audit << "," << SIM_VERSION << "," << blocks << std::endl;
    if (audit.rfind("FAIL", 0) == 0) {
        outFile.close();
        std::cerr << "Audit failed: " << audit << std::endl;
        return 2;
    }

    outFile.close();
    
    if (do_animation) {
        std::string script_file_name("script_"+std::to_string(Lx)+"x"+std::to_string(Ly)+"_T"+std::to_string(T)+"_f"+std::to_string(Lz)+ "_b" + std::to_string(bufferSize) + "_ex" + std::to_string(bufferExitRate) + ".txt");
        
        std::ofstream scriptFile(script_file_name);
        
        if (scriptFile.is_open()) {
            scriptFile << Lx << std::endl << Ly << std::endl;
            
            // Export I
            int index = 0;
            scriptFile << "[";
            for (const auto& input : Inputs) {
                int x = get_X_Node(input);
                int y = get_Y_Node(input, x);

                if (index > 0) 
                    scriptFile << ",";
                scriptFile << "(" << x << "," << y << ")";
                index++;
            }
            scriptFile << "]" << std::endl;
            
            // export OT
            index = 0;
            scriptFile << "[";
            for (const auto& output : OutputsWithDest) {
                int node = std::get<0>(output);
                int x = get_X_Node(node);
                int y = get_Y_Node(node, x);
                int z = std::get<1>(output);

                if (index > 0)
                    scriptFile << ",";
                scriptFile << "(" << x << ","<< y << "," << z <<")";
                index++;
            }
            scriptFile << "]" << std::endl;
            
            // export IA. Blocked locations
            index = 0;
            scriptFile << "[";
            for (const auto& inactive : Inactive) {
                int x = get_X_Node(inactive);
                int y = get_Y_Node(inactive, x);

                if (index > 0)
                    scriptFile << ",";
                scriptFile << "(" << x << "," << y << ")";
                index++;
            }
            scriptFile << "]" << std::endl;

            scriptFile << count_entered << std::endl; // export count
            
            scriptFile << "[";   // export script
            for (int t = 0; t < T1; ++t) {
                if (AnimationData[t].size() >0) {
                    if (t!=0) scriptFile << ",";
                    scriptFile << "[";
                    bool lFirst = true;
                    for( auto &takt_data : AnimationData[t]){
                        if (lFirst) lFirst = false;
                        else scriptFile << ",";
                        std::string lastMove = (std::get<3>(takt_data)) ? "True" :"False";
                        scriptFile << "(" << std::get<0>(takt_data) << ",(" << std::get<0>(std::get<1>(takt_data)) << "," << std::get<1>(std::get<1>(takt_data)) << "),(" << std::get<0>(std::get<2>(takt_data)) << "," << std::get<1>(std::get<2>(takt_data)) << ")," << lastMove << ")";
                    }
                    scriptFile << "]";
                }
            }
            scriptFile << "]" << std::endl;
            
            scriptFile << "{";
            int count = 0;
            for( auto &item : itemDest) {
                if (count!=0) scriptFile << ", ";
                scriptFile << count << ": " << item;
                count++;
            }
            scriptFile << "}" << std::endl;
        } else {
            std::cout << "Panic: can't open script file '" << script_file_name << "' for writing" << std::endl;
            exit(1);
        }
    }
    TEG.clear();
    return 0;
}

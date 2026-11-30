#include <boost/beast/version.hpp>

#include <iostream>

int main()
{
    std::cout << "sentiment-engine starting (" << BOOST_BEAST_VERSION_STRING << ")\n";
    return 0;
}

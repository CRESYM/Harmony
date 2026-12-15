#include "harmony_banner.h"

#include <ostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

constexpr const char kBanner[] = R"( ,ggg,        gg            ,ggg, ,ggggggggggg,   ,ggg, ,ggg,_,ggg,    _,gggggg,_      ,ggg, ,ggggggg,  ,ggg,         gg 
dP""Y8b       88           dP""8IdP"""88""""""Y8,dP""Y8dP""Y8dP""Y8b ,d8P""d8P"Y8b,   dP""Y8,8P"""""Y8bdP""Y8a        88 
Yb, `88       88          dP   88Yb,  88      `8bYb, `88'  `88'  `88,d8'   Y8   "8b,dPYb, `8dP'     `88Yb, `88        88 
 `"  88       88         dP    88 `"  88      ,8P `"  88    88    88d8'    `Ybaaad88P' `"  88'       88 `"  88        88 
     88aaaaaaa88        ,8'    88     88aaaad8P"      88    88    888P       `""""Y8       88        88     88        88 
     88"""""""88        d88888888     88""""Yb,       88    88    888b            d8       88        88     88        88 
     88       88  __   ,8"     88     88     "8b      88    88    88Y8,          ,8P       88        88     88       ,88 
     88       88 dP"  ,8P      Y8     88      `8i     88    88    88`Y8,        ,8P'       88        88     Y8b,___,d888 
     88       Y8,Yb,_,dP       `8b,   88       Yb,    88    88    Y8,`Y8b,,__,,d8P'        88        Y8,     "Y88888P"88,
     88       `Y8 "Y8P"         `Y8   88        Y8    88    88    `Y8  `"Y8888P"'          88        `Y8          ,ad8888
                                                                                                                 d8P" 88 
                                                                                                               ,d8'   88 
                                                                                                               d8'    88 
                                                                                                               88     88 
                                                                                                               Y8,_ _,88 
                                                                                                                "Y888P"  
)";

} // namespace

std::string_view harmonyAsciiBanner() {
	return kBanner;
}

void printHarmonyBanner(std::ostream& out) {
	out << kBanner << '\n';
}

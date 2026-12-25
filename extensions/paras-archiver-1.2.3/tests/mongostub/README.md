<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

Stand-in headers declaring the part of the MongoDB C++ driver API (bsoncxx,
mongocxx 3.6+) that `Archiver/DBLayer/Mongo/DBMongo.cpp` (the MongoDB backend
of the DBLayer) uses. They exist only so the
MongoDB storage can be compile-checked (`make check-archiver-mongo`) on hosts
without the driver; they are never linked. A build with the real driver is
the test of conformance.

add_executable(HtmlArticleTest
  HtmlArticleTest.cpp
  ${REPO_ROOT}/src/util/HtmlArticle.cpp
  ${REPO_ROOT}/src/util/UrlUtils.cpp
  ${REPO_ROOT}/lib/Epub/Epub/htmlEntities.cpp
)
target_include_directories(HtmlArticleTest PRIVATE
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/Epub
)
if(MSVC)
  target_compile_options(HtmlArticleTest PRIVATE /utf-8)
endif()
target_link_libraries(HtmlArticleTest PRIVATE GTest::gtest_main)
gtest_discover_tests(HtmlArticleTest)
